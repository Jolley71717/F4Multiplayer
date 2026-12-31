#include "game/WorkshopSync.h"
#include "BuildRules.h"
#include "game/ConsoleQueue.h"
#include "game/EffectTasks.h"
#include "Runtime.h"

#include "game/ActorTemplates.h"
#include "game/ArmorRacks.h"
#include "game/BaseScripts.h"
#include "game/BenchCompare.h"
#include "game/BuiltUse.h"
#include "game/MachineShare.h"
#include "game/BuiltWalk.h"
#include "game/BuriedPieces.h"
#include "game/ClickWatch.h"
#include "game/CopyCleanup.h"
#include "game/CopyIds.h"
#include "game/CopyParts.h"
#include "game/CraftingWorkshop.h"
#include "game/Drops.h"
#include "game/EngineRefs.h"
#include "game/HiddenCopies.h"
#include "game/HostRules.h"
#include "game/InventoryStacks.h"
#include "game/LeveledEntries.h"
#include "game/LinkedTargets.h"
#include "game/PlacedByPlayer.h"
#include "game/PlacingRules.h"
#include "game/PutAway.h"
#include "game/PutAwayCount.h"
#include "game/QuestActors.h"
#include "game/RefSet.h"
#include "game/RemoteEdits.h"
#include "game/RemotePlayers.h"
#include "game/SavedCopies.h"
#include "game/SavedScraps.h"
#include "game/SaveStrays.h"
#include "game/SendPacer.h"
#include "game/SharedMove.h"
#include "game/SettlementGoals.h"
#include "game/SettlerRequests.h"
#include "game/Spawns.h"
#include "game/Companions.h"
#include "SettlementRunners.h"
#include "SettlerJobs.h"
#include "SettlerRoster.h"
#include "TakenPieces.h"
#include "WorkshopStore.h"
#include "game/SettlerSpawns.h"
#include "game/SettlerTransfers.h"
#include "game/SharedWorkshop.h"
#include "game/UnlinkedPiece.h"
#include "game/WaitingOwn.h"
#include "game/WaitingServed.h"
#include "game/WorkshopApply.h"
#include "game/WorkshopAudit.h"
#include "game/WorkshopCells.h"
#include "game/WorkshopCleared.h"
#include "game/WorkshopDamage.h"
#include "game/WorkshopGraveyard.h"
#include "game/WorkshopInbox.h"
#include "game/WorkshopMove.h"
#include "game/WorkshopPower.h"
#include "game/WorkshopResend.h"
#include "game/WorkshopResources.h"
#include "game/WorkshopSettle.h"
#include "game/WorldSync.h"

#include "game/DeferredDelete.h"
#include "game/Destructibles.h"
#include "game/SaveGuard.h"
#include "game/Equipment.h"
#include "game/GameStop.h"
#include "game/Gifts.h"
#include "game/Hud.h"
#include "game/NpcNaming.h"
#include "game/NpcSync.h"
#include "game/OpenMenus.h"
#include "game/Papyrus.h"
#include "game/Puppets.h"
#include "game/StageRules.h"
#include "game/Storage.h"
#include "game/Story.h"
#include "game/HookChain.h"
#include "MainThread.h"
#include "Text.h"
#include "trace/Mark.h"

#include <set>

// A grid's links are kept in sets (BSTSet<PowerUtils::GridConnection>), which CommonLibF4 gives no equality: the same
// connection to the same piece, through the same connector.
template <>
struct std::equal_to<RE::PowerUtils::GridConnection>
{
	bool operator()(const RE::PowerUtils::GridConnection& a_lhs, const RE::PowerUtils::GridConnection& a_rhs) const noexcept
	{
		return a_lhs.connection == a_rhs.connection && a_lhs.connector == a_rhs.connector;
	}
};

namespace WorkshopSync
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using Key = std::pair<std::uint32_t, std::uint32_t>;  // (player, their reference ID)

		// A copy as we keep it: its handle, and its form ID and base, which find it again when the handle names nothing (its
		// cell unloaded and loaded again: see WorkshopApply::SameCopy). Read through Live, never through the handle alone.
		struct Copy
		{
			mutable RE::ObjectRefHandle ref;  // taken anew by Live
			Clock::time_point           placedAt;
			std::uint32_t               id = 0;
			std::uint32_t               base = 0;
			std::uint32_t               heir = 0;  // the copy kept of the same piece: what our player kept in this one goes into it (DiscardInto)
			mutable Clock::time_point   missedAt{};  // Live's last look under its ID that found nothing (its cell unloaded)
			mutable bool                gone = false;  // seen deleted, by us or by our game: what has its ID next isn't it (NoteIfGone)
		};

		constexpr auto    COPY_LOOK_EVERY = std::chrono::milliseconds(500);  // how often every copy is looked at (Frame)
		Clock::time_point nextCopyLook{};
		constexpr auto LOOK_AGAIN_AFTER = std::chrono::seconds(1);  // how often Live looks for a copy whose cell isn't loaded

		// The base a piece is reported and known by (WorkshopApply::ReportedBase): its own, or an actor's original when the
		// engine gave it a runtime base of its own (a templated turret, ExtraLeveledCreature). Zero when there is nothing to
		// report under.
		std::uint32_t BaseIdOf(const RE::TESObjectREFR& a_ref)
		{
			const auto    base = a_ref.GetObjectReference();
			const auto    baseId = base ? base->GetFormID() : 0;
			std::uint32_t original = 0;
			if (a_ref.As<RE::Actor>() && a_ref.extraList) {
				if (const auto leveled = a_ref.extraList->GetByType<RE::ExtraLeveledCreature>(); leveled && leveled->originalBase) {
					original = leveled->originalBase->GetFormID();
				}
			}
			return WorkshopApply::ReportedBase(baseId, original);
		}

		Copy MakeCopy(const RE::ObjectRefHandle& a_handle, Clock::time_point a_at)
		{
			Copy copy{ a_handle, a_at };
			if (const auto ref = a_handle.get()) {
				copy.id = ref->GetFormID();
				copy.base = BaseIdOf(*ref);
			}
			return copy;
		}

		std::uint32_t refound = 0;        // copies found again under their ID, their handle naming nothing (Live)
		std::uint32_t refoundLogged = 0;  // ... said in the log (the first few of a session)

		std::uint32_t recordsDropped = 0;     // references of ours gone with their record of changes dropped (Bury)
		std::uint32_t recordsNone = 0;        // ... that had no record to drop
		std::uint32_t recordsKept = 0;        // ... whose record the engine kept all the same (the piece may come back with its cell)
		std::uint32_t recordsKeptLogged = 0;
		std::uint32_t recordsPersistent = 0;  // ... buried while persistent: the engine's own deleted-flag record kept (WorkshopApply::DropsRecord)
		std::uint32_t basesDropped = 0;       // runtime bases of buried actors (a templated turret's) whose record went with the actor's (WorkshopApply::DropsBaseRecord)

		constexpr std::uint32_t PERSISTENT_FLAG = 1u << 10;  // the reference's form flag (as SaveGuard reads it)

		// What Bury buried this session (not persistent, so with its record dropped), watched in case its cell's next load makes
		// it again all the same (BuriedPieces; LookAtBuried). A load forgets it: the ids name the loaded game's references then.
		BuriedPieces::Book            buriedBook;
		std::uint32_t                 buriedSaid = 0;      // burials said in the log this session (the first BURIED_SAID)
		constexpr std::uint32_t       BURIED_SAID = 64;    // a leave buries a settlement's worth of copies at once
		std::uint32_t                 reburied = 0;        // buried ones found back alive and buried again
		std::uint32_t                 reburyGivenUp = 0;   // ...back again past BuriedPieces::MAX_BURIALS: left to SaveGuard
		Clock::time_point             nextBuriedLook{};
		constexpr auto                BURIED_LOOK_INTERVAL = std::chrono::seconds(1);

		// A reference of ours goes: switched off, marked deleted, and its record of changes dropped (WorkshopApply::DropsRecord),
		// so that its cell's next load does not make it again from a record the engine had written out already (a friend's
		// deleted generator copy, back alive after a trip away). The engine's own delete drops only a record not written out.
		// One buried while persistent keeps the engine's own record (the deleted flag; the load frees it, the save writes it
		// deleted). An actor's runtime base (a templated turret's) loses its record with the actor's (WorkshopApply::
		// DropsBaseRecord): an actor kept in memory through a load over a base the load freed is the stand-in crash SaveGuard
		// records, and SaveGuard::HandToLoad drops a stand-in's created base's record for the same reason; neither has a
		// record, so the load leaves both in memory, nobody's, and no save writes either. Workshop copies are not in SaveGuard's
		// book, so BeforeLoad never hands them over: the pair is settled here, at the burial.
		void Bury(RE::TESObjectREFR& a_ref)
		{
			const auto id = a_ref.GetFormID();
			const bool persistent = (a_ref.GetFormFlags() & PERSISTENT_FLAG) != 0;
			const auto base = a_ref.GetObjectReference();
			const auto baseId = base ? base->GetFormID() : 0;
			const bool actor = a_ref.As<RE::Actor>() != nullptr;
			const std::array<float, 3> at{ a_ref.data.location.x, a_ref.data.location.y, a_ref.data.location.z };
			EffectTasks::Retire(&a_ref);  // a turret copy's effects go with its AI process (EffectTask.h)
			a_ref.Disable();
			a_ref.SetDelete(true);
			if (!WorkshopApply::DropsRecord(id, persistent)) {
				if (WorkshopApply::DropOf(id, persistent, false, false) == WorkshopApply::RecordDrop::kPersistent) {
					++recordsPersistent;
					REX::INFO("WorkshopSync: {:08X} is deleted while persistent: the engine's own record of it is kept (the load frees it, the save writes it deleted)", id);
				}
				return;
			}
			// Watched from now on: SaveGuard keeps its record out of every save (and drops the one its cell's unload writes), and
			// LookAtBuried buries it again should its cell's load make it again. Said once (the first few of a session).
			SaveGuard::KeepBuried(id, baseId);
			if (buriedBook.Add(id, baseId, at) && buriedSaid < BURIED_SAID) {
				++buriedSaid;
				REX::INFO("WorkshopSync: {:08X} (base {:08X}) buried at {:.0f} {:.0f} {:.0f}: kept out of saves, and buried again if its cell brings it back", id, baseId, at[0],
					at[1], at[2]);
			}
			if (WorkshopApply::DropsBaseRecord(actor, baseId) && SaveGuard::Exclude(base)) {
				++basesDropped;
			}
			const bool had = SaveGuard::HasRecord(id);
			if (had) {
				SaveGuard::ExcludeOurs(&a_ref);
			}
			switch (WorkshopApply::DropOf(id, persistent, had, SaveGuard::HasRecord(id))) {
			case WorkshopApply::RecordDrop::kDropped:
				++recordsDropped;
				break;
			case WorkshopApply::RecordDrop::kNone:
				++recordsNone;
				break;
			case WorkshopApply::RecordDrop::kKept:
				++recordsKept;
				if (recordsKeptLogged++ < 8) {
					REX::WARN("WorkshopSync: {:08X} is deleted, but the engine still holds its record of changes: its cell's next load may bring it back", id);
				}
				break;
			default:
				break;
			}
		}

		bool IsWorkshopObject(const RE::TESObjectREFR* a_ref);
		void ForgetGraphTold(std::uint32_t a_copy);
		void NoteIfGone(const Copy& a_copy, RE::TESObjectREFR& a_ref);
		void RenewCopyId(const Copy& a_copy);
		void Unbuild(RE::TESObjectREFR& a_ref, RE::TESObjectREFR* a_bench, bool a_budgeted);
		void CountBeforeEngineRemoves(RE::TESObjectREFR& a_ref);  // a wire of ours not counted yet, at its destroyed event (below)
		void UnlinkFromBench(RE::TESObjectREFR& a_ref);           // off its workbench as the engine unlinks a piece (below)
		// The shared workshop (defined with it, below): a piece our workshop mode placed taken as a request of the host, and
		// whether a piece of ours waits for the host's answer (its moves and scraps are not reported meanwhile).
		bool HandOver(RE::TESObjectREFR* a_item, RE::TESObjectREFR* a_bench);
		bool IsPendingPiece(std::uint32_t a_id);
		bool IsReportedPiece(std::uint32_t a_id);  // ...waits as a build asked again that we had kept and reported as ours
		// A friend's own pieces at the host's settlements put away (PutAway, defined below): whether this workbench is one whose
		// pieces of ours are, and all of them shown again.
		bool PutsAwayAt(std::uint32_t a_bench);
		std::uint32_t RunnerOf(std::uint32_t a_bench);  // the friend whose game runs the settlement (SettlementRunners.h; 0: none). Any thread
		bool RunByAnother(std::uint32_t a_bench);       // ...and it isn't our player
		bool SharesBuiltAt(std::uint32_t a_bench);      // whether our game tells what our player built there before the session
		bool HostsBench(RE::TESObjectREFR* a_bench);    // the host's game: a settlement our player owns, and that our game runs
		void PutAwayShowAll(const char* a_why);
		void SettlersShowAll(const char* a_why);  // ...and our own runtime settlers there (PutAway::Settlers)
		void SettlersForgetWorld();
		bool OursPutAway(RE::Actor& a_actor);  // ...whether that actor is one of them, or waits to be
		const char* PendingNoticeOf(std::uint32_t a_id);  // the notice for a key on a copy something is asked of already (a scrap or a store)
		// A move (SharedMove, defined with the shared workshop): a report of the host's piece whose copy our player holds in
		// workshop mode is kept until the copy is let go (true: kept, not applied now).
		bool HoldBack(const std::pair<std::uint32_t, std::uint32_t>& a_key, const Protocol::WorkshopItem& a_item);
		// ...and the engine's placed event for that copy, which its drop sends: undone when the copy is let go.
		void NoteGrabPlaced(const RE::TESObjectREFR* a_item);
		void ForgetPlayed(std::uint32_t a_id);  // a machine of ours is gone: what it played last goes with it
		void WaitingGone(std::uint32_t a_id);  // (the shared workshop) a piece of ours that waited for the host is gone, and reported so
		void PlacedAnew(RE::TESObjectREFR& a_ref);  // (the shared workshop) what waits on a piece gone since that had its ID
		bool GrabHolds(std::uint32_t a_id);
		void AskRepair(RE::TESObjectREFR& a_copy);  // a wrecked copy's repair asked of the host (the damage mirror's section has the rest)
		// The shared workshop's settlers (SettlerRequests.h; defined with them, below): the answer to our player's job for one of
		// the host's settlers, and the host's game's serving of a friend's.
		void SettlerAnswered(std::uint32_t a_seq, std::uint8_t a_op, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending, std::uint32_t a_lacked);
		void ServeSettler(const Protocol::WorkshopRequest& a_request);
		void AnswerSettler(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why);  // a friend's job turned down or served
		// ...and the host's settlers named to friends (SettlerRoster.h): each frame of the shared workshop (the host's game
		// tells them, a friend's offers Command on them), and what goes when the world does (a_leaving: the session too).
		void SettlersFrame(Clock::time_point a_now);
		void SettlersForget(bool a_leaving);
		void AuditStrays(std::string_view a_when);
		void SharedBeforeSave();
		void DropPending(const SharedWorkshop::Pending& a_pending, const char* a_when);  // a piece of ours waiting for an answer goes
		SharedWorkshop::KeptNow KeptStateOf(std::uint32_t a_piece);  // how a piece kept as ours stands now (defined after KeepOwn)
		void WithdrawHosts(const SharedWorkshop::Pending& a_pending, const Key& a_hosts, const char* a_when);  // (defined after KeptStateOf)
		bool CellLooked(std::uint32_t a_cell);  // the cell look has seen this cell attached (defined with it, below)
		// The last reference a destroyed event named, on the main thread: what the host's store for a friend reads after its one
		// engine call (the engine's store deletes a created piece deferred, so the reference may be neither disabled nor deleted yet).
		std::uint32_t destroyedHere = 0;

		// The copy's reference: through its handle, or, once that names nothing (its cell unloaded), the reference under its
		// ID while that is the copy (WorkshopApply::SameCopy) and no workshop object of ours (an ID something else freed
		// and our own build took since), whose handle is kept from then on. None while its cell isn't loaded. Its graph is
		// made anew with its 3D: what we told the old one is forgotten. The look under its ID is put off for LOOK_AGAIN_AFTER
		// after a miss, unless a_now: one whose answer decides whether the copy is gone (WorkshopApply::Place's Refind).
		RE::NiPointer<RE::TESObjectREFR> Live(const Copy& a_copy, bool a_now = false)
		{
			if (auto ref = a_copy.ref.get()) {
				NoteIfGone(a_copy, *ref);
				return ref;
			}
			const auto now = Clock::now();
			if (a_copy.id == 0 || a_copy.gone || (!a_now && now - a_copy.missedAt < LOOK_AGAIN_AFTER)) {
				return {};  // (the Mirror asks four times a second for each copy)
			}
			RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_copy.id) };
			if (!ref || !WorkshopApply::SameCopy(a_copy.id, BaseIdOf(*ref), a_copy.base, ref->IsDeleted()) || IsWorkshopObject(ref.get())) {
				a_copy.missedAt = now;
				return {};
			}
			a_copy.ref = ref->GetHandle();
			RenewCopyId(a_copy);
			ForgetGraphTold(a_copy.id);
			++refound;
			if (refoundLogged < 16) {
				++refoundLogged;
				REX::INFO("WorkshopSync: copy {:08X} (base {:08X}) found again under its ID: its cell was unloaded and loaded again", a_copy.id, a_copy.base);
			}
			return ref;
		}

		// A report waiting to be sent, and the piece of the world it reports scrapped, if it does. A move or a scrap is kept
		// for after a link failure too (WorkshopResend).
		struct Outgoing
		{
			std::vector<std::uint8_t>             packet;
			std::uint32_t                         worldScrap = 0;
			std::optional<WorkshopResend::Report> report{};
		};

		bool                                                installed = false;
		std::mutex                                          outLock;
		// Reports wait here and go a few hundred a second (see SendPacer): a blueprint or a scrap-all of a big
		// settlement, sent at once, went past the server's event budget, and it dropped the excess.
		SendPacer::Queue<Outgoing>                          outgoing{ SendPacer::WORKSHOP_PER_SECOND, SendPacer::WORKSHOP_QUEUED };  // under outLock
		// Our moves and scraps a link failure may have lost, sent again once the session's building is here (WorkshopResend).
		WorkshopResend::Reports                             resends;            // under outLock
		bool                                                inSession = false;  // welcomed, and not left since: a link failure stays in it (under outLock)
		std::optional<Clock::time_point>                    lostAt;             // the link is down since, in a session (the main thread, as all below)
		WorkshopResend::Heard                               sessionWords;       // what the session said last of each piece of others'
		WorkshopResend::CatchUp                             catchUp;
		std::uint32_t                                       ourId = 0;           // our player ID in the session (OnWelcome)
		std::uint32_t                                       editsResent = 0;     // our reports sent again
		std::uint32_t                                       editsOvertaken = 0;  // ...not sent: someone else's was newer
		std::uint32_t                                       dropped = 0;  // reports dropped with the queue full (under outLock)
		std::atomic<std::uint32_t>                          unsoundRequests{ 0 };  // our requests not sent: numbers the server would refuse (PushShared)
		std::atomic<std::uint32_t>                          unsoundItems{ 0 };     // our reports not sent: a place, angles or scale friends refuse (Push)
		bool                                                droppedWarned = false;  // since the queue last ran empty (under outLock)
		std::map<Key, Copy>                                 copies;
		WorkshopApply::Twins<Key>                           twins;  // reports another friend's copy stands for (WorkshopApply::TwinOf)
		WorkshopInbox::Inbox<Key, Protocol::WorkshopItem>   inbox;  // other players' reports to place, and those waiting for their cell to load
		struct CopyId
		{
			std::uint32_t operator()(const Copy& a_copy) const { return a_copy.id; }
		};
		WorkshopGraveyard::List<Copy, CopyId>               graveyard;  // copies waiting to be deleted (WorkshopGraveyard.h)
		constexpr float                                    ADOPT_RADIUS = 4.0f;  // a copy left by an earlier session, at the same spot
		// How far from its workbench a piece may stand. The largest build area in the game (Spectacle
		// Island) reaches about 9,000 units from its bench; a piece claimed farther away is someone placing
		// things in the open world under a settlement's name.
		constexpr float                                     BUILD_REACH = 12000.0f;

		std::uint32_t reported = 0;
		WorkshopApply::Counts counts;  // what other players' reports did here
		std::uint32_t worldScrapped = 0;  // pieces of the world itself (a settlement's junk) scrapped by someone else
		std::uint32_t hostsPiecesTaken = 0;  // of those, the host's settlement's own linked pieces, taken out in full (TakeOutHostsPiece)
		std::atomic<std::uint32_t> worldAsked{ 0 };  // a friend's game: scraps and stores of a settlement's own pieces asked of the host (AskWorld)
		std::atomic<std::uint32_t> worldEditsRefused{ 0 };  // other players' moves and scraps of our settlements' own pieces not made here (WorldPieceEditApplies)
		// Who edits a settlement's own pieces from where (WorldPieceEditApplies), all on the main thread: where each friend has
		// been lately (sampled by Frame), how each friend's live edit of such a piece was judged as it came (none: its workbench's
		// place couldn't be read then, kept with where they were, judged when it is applied), and the live edits refused here
		// this session, refused again when the session sends them once more (a load, a rejoin). Bounded; forgotten when we leave.
		struct LiveEdit
		{
			std::optional<RemoteEdits::WorldEdit> judged;
			std::vector<RemoteEdits::Spot>        seen;  // while not judged: where the sender was when it came
		};
		constexpr std::size_t MAX_JUDGED_EDITS = 4096;
		RemoteEdits::Trail    editorTrail;
		Clock::time_point     editorSampleAt{};
		std::map<Key, LiveEdit> liveEdits;
		std::set<Key>         refusedLive;
		std::uint32_t         worldEditsUnjudged = 0;  // of those edits at our settlements, made because this game couldn't judge them
		std::uint32_t anchorRefused = 0;  // named something that is no workbench here as their workbench
		std::uint32_t scrapRefused = 0;   // scraps of the world refused: not junk workshop mode scraps, or outside the build area
		// Scraps waiting for their workbench's build-area volumes to load (the game can't tell whether the
		// piece is inside until they are): tried again as cells attach.
		std::unordered_set<std::uint32_t> scrapsDeferred;
		UnlinkedPiece::HeldScraps         scrapsHeld;  // ...and those our player holds: tried again once put down (Frame)
		// Anchors that were no workbench, warned about once each (cleared when full, so it stays small).
		std::unordered_set<std::uint32_t> badAnchorsWarned;
		constexpr std::size_t             MAX_BAD_ANCHORS_WARNED = 64;
		std::uint32_t itemsRescued = 0;   // copies of containers that held what we kept in them, emptied into our inventory first
		std::uint32_t itemsHandedOn = 0;  // ...of those, emptied into the copy kept of the same piece instead (DiscardInto)
		std::unordered_set<std::uint32_t> stockedBases;  // container bases refused for what they hold (logged once each)
		std::uint32_t                     unplaceable = 0;  // reports of a base we don't have, or that workshop mode doesn't build
		std::uint32_t                     scriptsAtCreate = 0;       // pieces Create made with their scripts started there (a copy whose base runs some)
		std::uint32_t                     scriptsAtFinish = 0;       // the host's pieces for a friend, made with their scripts left to the finish
		std::uint32_t                     copiesWithoutScripts = 0;  // copies made with none started: only the bookkeeping script (CopyStartsScripts)
		std::unordered_set<std::uint32_t> inertBases;                // those copies' bases (logged once each)
		std::unordered_set<std::uint32_t> unplaceableBases;  // logged once each
		std::int64_t  applyUsMax = 0;     // the longest frame's placing, in microseconds

		// Workshop::WorkshopCanScrapRef(TESObjectREFR&, bool): whether workshop mode lets a player scrap
		// the reference. Not one with the keyword that blocks scrapping; one whose base has a scrap
		// recipe, or a misc item with components. The bool is false in the game's own scrap check
		// (Workshop::CanScrapPlacementRef), which lets loose weapons, armor and misc items through.
		constexpr REL::ID CAN_SCRAP_REF{ 0, 0, 2194959 };

		// WorkshopKeyword: on the base of every settlement's workbench.
		constexpr std::uint32_t WORKSHOP_KEYWORD = 0x00054BA7;

		bool CanScrap(RE::TESObjectREFR& a_ref)
		{
			using func_t = bool (*)(RE::TESObjectREFR&, bool);
			static Runtime::Relocation<func_t> func{ CAN_SCRAP_REF };
			return func(a_ref, false);
		}

		// The form IDs of our copies, for the workshop event sinks (which may run off the game thread while
		// the game thread changes `copies`): kept in step with `copies` under its own lock.
		std::mutex                        copyIdsLock;
		CopyIds::Book                     copyIds;  // (each row for the reference it was made for alone: IsCopy)
		// The workbench each copy's report named, for the crafting menus' gather (CraftingWorkshop.h), which runs on the
		// menu's thread. Under copyIdsLock, in step with copyIds.
		CraftingWorkshop::Benches copyBenches;
		// Whose piece each copy is (the builder's player id), for the shared workshop's picks (which run on whatever thread
		// workshop mode's pick does). Under copyIdsLock, in step with copyIds.
		std::unordered_map<std::uint32_t, std::uint32_t> copyBuilders;

		// Our copies of friends' lights (LIGH) shown powered, by form ID: their light is made as the game makes a powered
		// workshop light's (LightPoweredHook). Under its own lock: the game makes lights on its loading threads too.
		std::mutex                        litLock;
		std::unordered_set<std::uint32_t> litCopies;
		// The pieces the plugins placed at the host's settlements that the host's game powers (WorkshopPower::Placed). Under
		// litLock too: the engine asks whether a piece is powered on its own threads.
		std::unordered_set<std::uint32_t> placedOn;

		bool HostPowers(std::uint32_t a_id)
		{
			std::scoped_lock l{ litLock };
			return placedOn.contains(a_id);
		}

		CopyParts::Pressable pressable;      // copies whose parts our player may press for their builder's game
		CopyParts::Book copyParts;           // copies whose script is to place its parts (an elevator's buttons)
		std::uint32_t   copyPartsGiven = 0;  // ...told their cell attached
		std::uint32_t   copyPartsGone = 0;   // parts deleted with their copy

		// What is kept of a copy by its ID outside copyIdsLock.
		void ForgetBeside(std::uint32_t a_id)
		{
			copyParts.Forget(a_id);
			pressable.Forget(a_id);
			std::scoped_lock l{ litLock };
			litCopies.erase(a_id);
		}

		void NoteCopy(const Copy& a_copy, std::uint32_t a_bench, std::uint32_t a_builder)
		{
			if (a_copy.id != 0) {
				bool another = false;
				{
					std::scoped_lock l{ copyIdsLock };
					another = copyIds.Note(a_copy.id, { a_copy.ref.get_handle(), a_copy.base });
					copyBenches.Note(a_copy.id, a_bench);
					copyBuilders[a_copy.id] = a_builder;
				}
				if (another) {
					ForgetBeside(a_copy.id);
				}
				if (CopyParts::Carries(RE::TESForm::GetFormByID(a_copy.base))) {
					copyParts.Note(a_copy.id);
				}
			}
		}

		// One whose cell is unloaded (its handle naming nothing) is forgotten too, by the last handle we knew it by. A copy
		// made since under the ID of one that was lost keeps its rows.
		void ForgetCopy(const Copy& a_copy)
		{
			if (a_copy.id == 0) {
				return;
			}
			{
				std::scoped_lock l{ copyIdsLock };
				if (!copyIds.Forget(a_copy.id, a_copy.ref.get_handle())) {
					return;
				}
				copyBenches.Forget(a_copy.id);
				copyBuilders.erase(a_copy.id);
			}
			ForgetBeside(a_copy.id);
		}

		// The copy's reference, just looked at: deleted (a destruction stage of our own game's does that to a barrel), its ID is
		// anybody's once it is let go.
		void NoteIfGone(const Copy& a_copy, RE::TESObjectREFR& a_ref)
		{
			if (a_copy.gone || !a_ref.IsDeleted()) {
				return;
			}
			a_copy.gone = true;
			std::scoped_lock l{ copyIdsLock };
			copyIds.Gone(a_copy.id, a_copy.ref.get_handle());
		}

		// Found again under its ID with a new handle (Live).
		void RenewCopyId(const Copy& a_copy)
		{
			std::scoped_lock l{ copyIdsLock };
			copyIds.Renewed(a_copy.id, a_copy.ref.get_handle());
		}

		// Our player placed this piece: if its ID was a lost copy's, nothing of that one is this one's.
		void PlacedNoCopy(RE::TESObjectREFR& a_ref)
		{
			const auto id = a_ref.GetFormID();
			const auto handle = a_ref.GetHandle().get_handle();
			{
				std::scoped_lock l{ copyIdsLock };
				if (!copyIds.Placed(id, handle)) {
					return;
				}
				copyBenches.Forget(id);
				copyBuilders.erase(id);
			}
			ForgetBeside(id);
			for (const auto& [key, copy] : copies) {
				if (copy.id == id && copy.ref.get_handle() != handle) {
					copy.gone = true;
				}
			}
			REX::INFO("WorkshopSync: {:08X}, just placed here, has the ID of a copy our game deleted: ours, not that copy", id);
		}

		void ForgetAllCopies()
		{
			copyParts.ForgetAll();
			pressable.Publish({});
			{
				std::scoped_lock l{ copyIdsLock };
				copyIds.Clear();
				copyBenches.Clear();
				copyBuilders.clear();
			}
			std::scoped_lock l{ litLock };
			litCopies.clear();
		}

		// Any thread. The engine is asked outside our lock, and only of a reference whose ID is a copy's.
		bool IsCopy(const RE::TESObjectREFR* a_ref)
		{
			const auto id = a_ref->GetFormID();
			{
				std::scoped_lock l{ copyIdsLock };
				if (!copyIds.Has(id)) {
					return false;
				}
			}
			const CopyIds::Now now{ const_cast<RE::TESObjectREFR*>(a_ref)->GetHandle().get_handle(), BaseIdOf(*a_ref) };
			std::scoped_lock   l{ copyIdsLock };
			return copyIds.Is(id, now);
		}

		// Pieces of the world itself reported scrapped this session, or on their way to be: by the
		// destroyed sink (which may run off the game thread), or found scrapped in the save by the walk
		// (SavedScraps::Ledger: each once).
		SavedScraps::Ledger sentScraps;

		// What the session keeps as ours, looked for in our world (WorkshopAudit): what it lacks is reported gone. Taken on
		// the main thread (in a frame, a message of the session's, net status; a load's own thread only while no frame
		// works), and held there across the audit's engine looks (AuditFrame: up to LOOKS_PER_ROUND form and cell reads).
		std::mutex           auditLock;
		WorkshopAudit::Audit audit;  // under auditLock
		// How long each attached cell has been (CellAges), and the audit's time: frames while the world is settled (AuditFrame).
		WorkshopAudit::CellAges cellAges;      // under auditLock
		WorkshopAudit::Duration auditClock{};  // under auditLock
		std::optional<std::chrono::steady_clock::time_point> lastAuditFrame;  // under auditLock

		// The pieces we reported since the audit last heard (Push), handed to it on the main thread (TakeReported). Defensive:
		// the workshop sinks already hand their events to the main thread (OnMain, MainThread::Post), so no report is known
		// to come from another thread today; but Push is reached from many places, and one off the main thread, perhaps
		// inside the engine's own locks, would otherwise wait for auditLock while the main thread holds it across its engine
		// looks. Under reportedLock, under which nothing else is taken. Capped: a mark missed only leaves the piece looked
		// for, and one we reported stands (found) or is gone as our report said; those missed are counted (reportsUnheard).
		constexpr std::size_t      MAX_REPORTED_WAITING = WorkshopAudit::MAX_KEPT;
		std::mutex                 reportedLock;
		std::vector<std::uint32_t> reportedInbox;          // under reportedLock
		std::uint32_t              reportedUnheard = 0;    // ever: past the cap (under reportedLock)

		// The same reports for the comparison with the workbenches' lists (BenchCompare), whole: taken by CompareFrame. One
		// missed past the cap is a piece it takes for new, reported again as it stands.
		std::vector<std::pair<Protocol::WorkshopItem, std::uint32_t>> compareInbox;  // under reportedLock

		// Under auditLock: what we reported since goes first, before the audit is asked anything else or given the server's
		// list, as when Push told it at once.
		void TakeReported()
		{
			std::vector<std::uint32_t> ids;
			{
				std::scoped_lock r{ reportedLock };
				ids.swap(reportedInbox);
			}
			for (const auto id : ids) {
				audit.Reported(id);
			}
		}

		// Forgets the list and the cells' ages (a load, the world gone, the session left).
		void ClearAudit()
		{
			std::scoped_lock a{ auditLock };
			TakeReported();  // reported before the list went: nothing the next list holds is theirs to take out
			audit.Clear();
			cellAges.Clear();
			lastAuditFrame.reset();
		}

		// False if it is not sent: dropped (too many waiting to be sent), or numbers no friend takes.
		// a_handle: the piece's reference's (UsedIds.h).
		bool Push(const Protocol::WorkshopItem& a_item, std::uint32_t a_handle)
		{
			// A place, angles or scale the engine hands us as no finite number: friends' games refuse the report. A piece placed
			// or moved so is not reported (where it went is not known, and nothing reports it later: the settle watch starts with a
			// report); one scrapped is, its transform cleared, as that it is gone is what matters.
			auto item = a_item;
			if (!Protocol::SaneTransform(item)) {
				if (item.op != Protocol::WorkshopOp::kScrapped) {
					if (unsoundItems++ == 0) {
						REX::WARN("WorkshopSync: our {:08X} (base {:08X}) is not reported: its place, angles or scale are no numbers friends' games take", item.refId, item.base);
					}
					return false;
				}
				std::ranges::fill(item.position, 0.0f);
				std::ranges::fill(item.rotation, 0.0f);
				item.scale = 1.0f;
			}
			const auto worldScrap = item.op == Protocol::WorkshopOp::kScrapped && Protocol::IsShareableRef(item.refId) ? item.refId : 0;
			{
				std::scoped_lock l{ outLock };
				if (!outgoing.Push({ Protocol::Encode(item, Protocol::MessageType::kReportWorkshopItem), worldScrap,
						WorkshopResend::Report{ item, UsedIds::Of(item.refId, a_handle) } })) {
					++dropped;
					if (!std::exchange(droppedWarned, true)) {
						REX::WARN("WorkshopSync: {} reports wait to be sent; dropping more until they go (the others won't see those pieces)", outgoing.Size());
					}
					return false;
				}
				++reported;
			}
			bool first = false;
			{
				std::scoped_lock r{ reportedLock };
				if (reportedInbox.size() < MAX_REPORTED_WAITING) {
					reportedInbox.push_back(item.refId);
				} else {
					first = reportedUnheard++ == 0;
				}
				if (!Protocol::IsShareableRef(item.refId) && compareInbox.size() < MAX_REPORTED_WAITING) {
					compareInbox.emplace_back(item, a_handle);
				}
			}
			if (first) {
				REX::WARN("WorkshopSync: {} reports wait for the audit to hear of them; it won't hear of more until it does (they are looked for again)", MAX_REPORTED_WAITING);
			}
			return true;
		}

		// WorkshopItemKeyword: what links each of a settlement's workshop items to its workbench.
		constexpr std::uint32_t WORKSHOP_ITEM_KEYWORD = 0x00054BA6;

		// A power wire's shape, from its ExtraBendableSplineParams (whose members CommonLibF4 keeps
		// private): slack, thickness and the half extents from 0x18, whether an end hangs loose at 0x2C (a
		// wire still being strung). None if it has none, or an end is loose.
		std::optional<Protocol::WireShape> WireShapeOf(const RE::TESObjectREFR& a_wire)
		{
			const auto params = a_wire.extraList ? a_wire.extraList->GetByType<RE::ExtraBendableSplineParams>() : nullptr;
			if (!params) {
				return std::nullopt;
			}
			const auto bytes = reinterpret_cast<const std::uint8_t*>(params);
			const auto raw = reinterpret_cast<const float*>(bytes + 0x18);
			if (bytes[0x2C] != 0) {
				return std::nullopt;
			}
			Protocol::WireShape shape;
			shape.slack = raw[0];
			shape.thickness = raw[1];
			shape.halfExtents[0] = raw[2];
			shape.halfExtents[1] = raw[3];
			shape.halfExtents[2] = raw[4];
			return Protocol::Sane(shape) ? std::optional{ shape } : std::nullopt;
		}

		bool IsWire(const RE::TESBoundObject* a_base)
		{
			return a_base && a_base->Is(RE::ENUM_FORM_ID::kBNDS);
		}

		// The workbench the reference is linked to as one of its workshop items, if any (and in memory: a workbench always
		// is). Read through LinkedTargets: the entry may hold the bench's form ID rather than its address.
		RE::TESObjectREFR* BenchOf(const RE::TESObjectREFR& a_ref)
		{
			return LinkedTargets::Under(a_ref, WORKSHOP_ITEM_KEYWORD);
		}

		// The wires strung to the reference (its power links that are wires).
		std::vector<RE::NiPointer<RE::TESObjectREFR>> WiresOf(const RE::TESObjectREFR& a_ref)
		{
			std::vector<RE::NiPointer<RE::TESObjectREFR>> wires;
			const auto links = a_ref.extraList ? a_ref.extraList->GetByType<RE::ExtraPowerLinks>() : nullptr;
			if (!links) {
				return wires;
			}
			for (const auto& link : links->powerLinks) {
				RE::NiPointer<RE::TESObjectREFR> other{ SaveGuard::LookUp<RE::TESObjectREFR>(link.formID) };
				if (other && IsWire(other->GetObjectReference())) {
					wires.push_back(other);
				}
			}
			return wires;
		}

		// The actors (turrets, robots) our game reported placed in this session, by their ids here: shared as pieces, so never
		// as spawns too (BuiltWalk::PieceActor). Kept across a load (the session's server keeps the pieces across it) and
		// emptied when the session is left. The sinks report off the game thread: under its own lock.
		constexpr std::size_t             MAX_ACTOR_PIECES = 4096;
		std::mutex                        actorPiecesLock;
		std::unordered_map<std::uint32_t, std::uint32_t> actorPieces;  // by id, the workbench it was reported at. Under actorPiecesLock

		void NoteActorPiece(const RE::TESObjectREFR& a_ref, std::uint32_t a_bench, std::uint8_t a_op)
		{
			if (!a_ref.As<RE::Actor>()) {
				return;
			}
			std::scoped_lock l{ actorPiecesLock };
			if (a_op == Protocol::WorkshopOp::kPlaced) {
				if (actorPieces.size() < MAX_ACTOR_PIECES || actorPieces.contains(a_ref.GetFormID())) {
					actorPieces[a_ref.GetFormID()] = a_bench;
				}
			} else {
				actorPieces.erase(a_ref.GetFormID());
			}
		}

		bool        Buildable(const RE::TESBoundObject* a_base);
		std::string WhyNoTurret(const RE::TESBoundObject& a_base);
		std::mutex                        untoldLock;
		std::unordered_set<std::uint32_t> untoldBases;  // under untoldLock: bases of ours not reported (BuiltWalk::Tells), logged once each

		std::mutex          refusalsLock;
		PieceRefusals::Gate refusals;  // under refusalsLock

		// A piece that doesn't come to the other game, in the log of the game that refuses it: a line for each reason and
		// workbench at a time (PieceRefusals::Gate). Any thread (our workshop events come off the main one).
		void SayRefused(std::string_view a_whose, std::uint32_t a_ref, std::uint32_t a_base, std::uint32_t a_bench, PieceRefusals::Why a_why, std::string_view a_what)
		{
			std::optional<std::uint32_t> unsaid;
			{
				std::scoped_lock l{ refusalsLock };
				unsaid = refusals.Say(a_why, a_bench, PieceRefusals::Clock::now());
			}
			if (unsaid) {
				REX::INFO("WorkshopSync: {} {:08X} (base {:08X}) at workbench {:08X} is {}: {} ({} more like it since the last such line)", a_whose, a_ref, a_base, a_bench, a_what,
					PieceRefusals::Name(a_why), *unsaid);
			}
		}

		// False if nothing was reported.
		bool ReportRef(RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_workshop, std::uint8_t a_op)
		{
			const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
			// Said of what is placed only: a copy scrapped or moved by the engine is reported by nobody, rightly and often.
			const auto untold = [&](PieceRefusals::Why a_why) {
				if (a_op == Protocol::WorkshopOp::kPlaced) {
					SayRefused("our", a_ref->GetFormID(), base->GetFormID(), a_workshop ? a_workshop->GetFormID() : 0, a_why, "not told to the others");
				}
				return false;
			};
			if (!base) {
				return false;
			}
			if (IsCopy(a_ref)) {
				return GrabHolds(a_ref->GetFormID()) ? false : untold(PieceRefusals::Why::kCopyHere);  // a friend's piece: theirs, not something we built
			}
			if (Drops::IsCopyRef(a_ref->GetFormID())) {
				return untold(PieceRefusals::Why::kDropHere);  // ...or a friend's drop
			}
			if (a_ref == a_workshop || IsWorkbenchAnchor(a_ref)) {
				// A settlement's workbench is never one of its pieces (a console report of the wrong reference): kept as built,
				// it would be sent at every join, and scrapped, every friend's game would scrap its own workbench.
				return false;
			}
			const auto baseId = BaseIdOf(*a_ref);
			if (baseId == 0) {
				return untold(PieceRefusals::Why::kRuntimeBase);  // a base made at runtime exists only here, and names no original (a templated turret's does)
			}
			if (!WorkshopApply::Shared(true, Equipment::IsPowerArmorFrame(base))) {
				return false;  // a frame moved in workshop mode: RemotePlayers shares it, as parked
			}
			const auto told = RE::TESForm::GetFormByID<RE::TESBoundObject>(baseId);
			if (!BuiltWalk::Tells(a_op, a_ref->GetFormID(), told && (Buildable(told) || IsWire(told)))) {
				if (std::scoped_lock l{ untoldLock }; untoldBases.size() < 64 && untoldBases.insert(baseId).second) {
					REX::INFO("WorkshopSync: our {:08X} is not reported placed: its base {:08X} is {}, which no friend's game takes for a piece workshop mode builds{}", a_ref->GetFormID(), baseId,
						told ? told->GetFormTypeString() : "not in this game", told ? WhyNoTurret(*told) : std::string{});
				}
				return false;
			}
			std::optional<Protocol::WireShape> wire;
			if (IsWire(base) && a_op == Protocol::WorkshopOp::kPlaced) {
				wire = WireShapeOf(*a_ref);
				if (!wire) {
					return untold(PieceRefusals::Why::kNoWireShape);  // still being strung, or a shape no friend's game would take
				}
			}
			Protocol::WorkshopItem item;
			item.refId = a_ref->GetFormID();
			item.op = a_op;
			item.base = baseId;
			item.workshop = a_workshop ? a_workshop->GetFormID() : 0;
			item.position[0] = a_ref->data.location.x;
			item.position[1] = a_ref->data.location.y;
			item.position[2] = a_ref->data.location.z;
			item.rotation[0] = a_ref->data.angle.x;
			item.rotation[1] = a_ref->data.angle.y;
			item.rotation[2] = a_ref->data.angle.z;
			item.scale = a_ref->refScale / 100.0f;
			item.wire = wire;
			if (!Push(item, a_ref->GetHandle().get_handle())) {
				return false;
			}
			NoteActorPiece(*a_ref, a_workshop ? a_workshop->GetFormID() : 0, a_op);
			return true;
		}

		// Pieces placed or moved, looked at again over the next seconds (WorkshopSettle): reported again where the
		// game ends up putting them. Noted by the event sinks (which may run off the game thread) under the lock, and
		// looked at by Frame.
		std::mutex            settleLock;
		WorkshopSettle::Watch settle;  // under settleLock
		std::uint32_t         settledAgain = 0;
		std::uint32_t         putBack = 0;  // pieces drawn where they stand again (WorkshopSettle::PutBack)

		WorkshopMove::Transform TransformOf(const RE::TESObjectREFR& a_ref)
		{
			return { { a_ref.data.location.x, a_ref.data.location.y, a_ref.data.location.z }, { a_ref.data.angle.x, a_ref.data.angle.y, a_ref.data.angle.z }, a_ref.refScale / 100.0f };
		}

		// A piece of ours just reported placed or moved (no wire: its ends tell where it goes).
		void SettleLater(RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_workshop)
		{
			const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
			if (!base || !a_workshop || IsWire(base)) {
				return;
			}
			std::scoped_lock l{ settleLock };
			settle.Reported(UsedIds::Of(a_ref->GetFormID(), a_ref->GetHandle().get_handle()), a_workshop->GetFormID(), TransformOf(*a_ref), Clock::now());
		}

		struct SettleEngine
		{
			UsedIds::Reference ReferenceOf(std::uint32_t a_ref)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
				return UsedIds::Of(a_ref, ref ? ref->GetHandle().get_handle() : 0);
			}

			std::optional<WorkshopMove::Transform> TransformOf(std::uint32_t a_ref)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
				if (!ref || ref->IsDisabled() || ref->IsDeleted()) {
					return std::nullopt;
				}
				if (const auto root = ref->Get3D()) {
					const auto base = ref->GetObjectReference();
					const bool loose = ref->As<RE::Actor>() || !base || base->Is(RE::ENUM_FORM_ID::kMISC) || IsWire(base);
					const auto drawn = root->world.translate;
					if (WorkshopSettle::PutBack(drawn.GetDistance(ref->data.location), OpenMenus::Open(OpenMenus::Menu::kWorkshop), loose)) {
						REX::INFO("WorkshopSync: {:08X} was left drawn at {:.0f} {:.0f} {:.0f} (workshop mode closed while it was being moved), but stands at {:.0f} {:.0f} {:.0f}: drawn there again",
							a_ref, drawn.x, drawn.y, drawn.z, ref->data.location.x, ref->data.location.y, ref->data.location.z);
						ref->Update3DPosition(true);
						++putBack;
					}
				}
				return WorkshopSync::TransformOf(*ref);
			}

			bool Report(std::uint32_t a_ref, std::uint32_t a_workshop)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
				const auto workshop = SaveGuard::LookUp<RE::TESObjectREFR>(a_workshop);
				if (!ref || !ReportRef(ref, workshop, Protocol::WorkshopOp::kPlaced)) {
					return false;
				}
				REX::DEBUG("WorkshopSync: {:08X} stands somewhere else since it was reported: reported again at {:.0f} {:.0f} {:.0f} rz={:.2f}", a_ref, ref->data.location.x,
					ref->data.location.y, ref->data.location.z, ref->data.angle.z);
				++settledAgain;
				return true;
			}
		};

		void CheckSettled(Clock::time_point a_now)
		{
			SettleEngine     engine;
			std::scoped_lock l{ settleLock };
			settle.Check(engine, a_now);
		}

		// Moving a piece moves the wires strung to it, but the game tells of no move of theirs: they are
		// reported again once the game has redrawn them (a moment after the move). Taken by the event sinks
		// (which may run off the game thread) under the lock, and reported by Frame.
		constexpr auto WIRE_SETTLE = std::chrono::milliseconds(500);

		struct WireCheck
		{
			std::uint32_t     piece;
			std::uint32_t     workshop;
			Clock::time_point due;
		};

		std::mutex             wireChecksLock;
		std::vector<WireCheck> wireChecks;  // under wireChecksLock

		void CheckWiresLater(const RE::TESObjectREFR* a_piece, const RE::TESObjectREFR* a_workshop)
		{
			if (!a_piece || !a_workshop) {
				return;
			}
			std::scoped_lock l{ wireChecksLock };
			if (wireChecks.size() < 256) {
				wireChecks.push_back({ a_piece->GetFormID(), a_workshop->GetFormID(), Clock::now() + WIRE_SETTLE });
			}
		}

		void ReportMovedWires(Clock::time_point a_now)
		{
			std::vector<WireCheck> due;
			{
				std::scoped_lock l{ wireChecksLock };
				if (wireChecks.empty()) {
					return;
				}
				std::erase_if(wireChecks, [&](const WireCheck& a_check) {
					if (a_check.due > a_now) {
						return false;
					}
					due.push_back(a_check);
					return true;
				});
			}
			for (const auto& check : due) {
				const RE::NiPointer<RE::TESObjectREFR> piece{ SaveGuard::LookUp<RE::TESObjectREFR>(check.piece) };
				const auto                             workshop = SaveGuard::LookUp<RE::TESObjectREFR>(check.workshop);
				if (!piece || !workshop || piece->IsDisabled() || piece->IsDeleted()) {
					continue;
				}
				for (const auto& wire : WiresOf(*piece)) {
					if (!wire->IsDisabled() && !wire->IsDeleted()) {
						ReportRef(wire.get(), workshop, Protocol::WorkshopOp::kPlaced);
					}
				}
			}
		}

		void LogEvent(const char* a_what, const RE::TESObjectREFR* a_ref, const RE::TESObjectREFR* a_workshop)
		{
			const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
			REX::DEBUG("WorkshopSync: {} {:08X} base {:08X} ({}) at workbench {:08X}", a_what, a_ref ? a_ref->GetFormID() : 0, base ? base->GetFormID() : 0,
				base ? base->GetFormTypeString() : "none", a_workshop ? a_workshop->GetFormID() : 0);
		}

		// The workshop's events' work, on the main thread. The engine sends most of them there, inside its own call (workshop
		// mode's placement, and our own Notify of a finish, an adoption or a scrap, which expect the sink to have run by the time
		// they return), and those run at once as ever. But a wire strung in real workshop mode comes from a workshop job thread
		// (the rig: "WorkshopSync::HandOver ran off the main thread"), and the sinks read and change what the main thread uses
		// every frame (the requests, the copies, the HUD, the engine's own references): such an event's work is handed to the main
		// thread (MainThread::Post), its references held (NiPointer) and judged again when it runs: still the same form, of
		// the same base, and, for a placement or a move, still under its id and not deleted. One that changed meanwhile is
		// dropped, said for the first few.
		std::atomic<std::uint32_t> eventsPosted{ 0 };   // workshop events that came off the main thread, their work posted
		std::atomic<std::uint32_t> eventsDropped{ 0 };  // ...and dropped when it ran: the reference had changed
		// Bumped as a load starts and as a game is loaded or started: posted work from before it names the world gone (a destroyed
		// event would report a scrap into the loaded game's session), and is dropped.
		std::atomic<std::uint32_t> loadGeneration{ 0 };

		using EventWork = void (*)(RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_bench);

		// Whether a reference held for posted work is still what the event named (a_live: also still under its id, not deleted).
		bool StillSame(RE::TESObjectREFR* a_ref, std::uint32_t a_id, const RE::TESBoundObject* a_base, bool a_live)
		{
			if (!a_ref) {
				return a_id == 0;
			}
			if (a_ref->GetFormID() != a_id || a_ref->GetObjectReference() != a_base) {
				return false;
			}
			return !a_live || (!a_ref->IsDeleted() && RE::TESForm::GetFormByID(a_id) == a_ref);
		}

		void OnMain(const char* a_what, const RE::NiPointer<RE::TESObjectREFR>& a_ref, const RE::NiPointer<RE::TESObjectREFR>& a_bench, bool a_live, EventWork a_work)
		{
			if (MainThread::IsMain()) {
				a_work(a_ref.get(), a_bench.get());
				return;
			}
			// Only the fields read here, off the main thread: the ids and the base pointer, all fixed while the event holds the forms.
			const auto id = a_ref ? a_ref->GetFormID() : 0;
			const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
			const auto benchId = a_bench ? a_bench->GetFormID() : 0;
			const auto generation = loadGeneration.load();
			if (eventsPosted.fetch_add(1) < 4) {
				REX::INFO("WorkshopSync: the workshop's {} event of {:08X} (workbench {:08X}) came off the main thread: its work runs there, at the next frame", a_what, id, benchId);
			}
			MainThread::Post([a_what, a_live, a_work, id, base, benchId, generation, ref = a_ref, bench = a_bench] {
				if (generation != loadGeneration.load()) {
					if (eventsDropped.fetch_add(1) < 4) {
						REX::INFO("WorkshopSync: the workshop's {} event of {:08X}, posted to the main thread, dropped there: a load came between", a_what, id);
					}
					return;
				}
				if (!StillSame(ref.get(), id, base, a_live) || (bench ? bench->GetFormID() : 0) != benchId) {
					if (eventsDropped.fetch_add(1) < 4) {
						REX::INFO("WorkshopSync: the workshop's {} event of {:08X}, posted to the main thread, dropped there: the reference changed meanwhile", a_what, id);
					}
					return;
				}
				a_work(ref.get(), bench.get());
			});
		}

		// Our player moved or scrapped a piece of the world itself (reported): a friend's move of it that waits here for its
		// cell, or is still in line, is older, and goes; after our player's scrap, a friend's scrap of it goes too, but our
		// player's move leaves a friend's scrap where it is (a scrapped piece is gone for everyone: WorkshopApply::ForgetOlderOf). On the main
		// thread (the workshop's events are handled there), as the line is.
		void OursNewer(std::uint32_t a_ref, std::uint8_t a_op, std::string_view a_what)
		{
			if (const auto gone = WorkshopApply::ForgetOlderOf(inbox, a_ref, std::optional<Key>{}, a_op); gone > 0) {
				counts.olderForgotten += static_cast<std::uint32_t>(gone);
				REX::INFO("WorkshopSync: our player {} {:08X}: {} older move{} or scrap{} of it by friends, waiting here, dropped", a_what, a_ref, gone, gone == 1 ? "" : "s",
					gone == 1 ? "" : "s");
			}
		}

		void OnPlaced(RE::TESObjectREFR* a_item, RE::TESObjectREFR* a_bench)
		{
			LogEvent("placed", a_item, a_bench);
			if (a_item && !GrabHolds(a_item->GetFormID())) {
				PlacedNoCopy(*a_item);  // (the drop of a copy our player holds is a placed event too)
				PlacedAnew(*a_item);
			}
			NoteGrabPlaced(a_item);  // (SharedMove) the drop of the copy our player holds: undone when it is let go
			if (HandOver(a_item, a_bench)) {
				return;  // asked of the host (or taken off): not ours to report
			}
			if (ReportRef(a_item, a_bench, Protocol::WorkshopOp::kPlaced)) {
				SettleLater(a_item, a_bench);
			}
		}

		void OnMoved(RE::TESObjectREFR* a_item, RE::TESObjectREFR* a_bench)
		{
			LogEvent("moved", a_item, a_bench);
			if (a_item && IsPendingPiece(a_item->GetFormID())) {
				return;  // asked of the host where it was placed: the host's piece is where it stands
			}
			if (ReportRef(a_item, a_bench, Protocol::WorkshopOp::kPlaced)) {
				SettleLater(a_item, a_bench);
				OursNewer(a_item->GetFormID(), Protocol::WorkshopOp::kPlaced, "moved");
			}
			CheckWiresLater(a_item, a_bench);
		}

		void OnDestroyed(RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_bench)
		{
			LogEvent("destroyed", a_ref, a_bench);
			const auto id = a_ref ? a_ref->GetFormID() : 0;
			ForgetPlayed(id);
			// Our copy of a friend's drop, scrapped: the item is our player's take now (they have its components), so it
			// goes for everyone. Not a workshop piece of ours to report.
			if (Drops::OnScrapped(id, a_bench ? a_bench->GetFormID() : 0)) {
				return;
			}
			if (IsPendingPiece(id) && !IsReportedPiece(id)) {
				return;  // never reported placed: nothing to report scrapped (the host's piece, if made, stands)
			}
			// The wires strung to it go with it: the game takes them away and tells of no scrap of theirs.
			if (a_ref && !IsWire(a_ref->GetObjectReference())) {
				for (const auto& wire : WiresOf(*a_ref)) {
					ReportRef(wire.get(), a_bench, Protocol::WorkshopOp::kScrapped);
				}
			}
			WaitingGone(id);
			const bool world = Protocol::IsShareableRef(id);
			if (world && !sentScraps.Note(id)) {
				return;  // reported already
			}
			if (!ReportRef(a_ref, a_bench, Protocol::WorkshopOp::kScrapped)) {
				if (world) {
					sentScraps.Forget(id);
				}
			} else if (world) {
				OursNewer(id, Protocol::WorkshopOp::kScrapped, "scrapped");
			}
		}

		class PlacedSink : public RE::BSTEventSink<RE::Workshop::ItemPlacedEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::Workshop::ItemPlacedEvent& a_event, RE::BSTEventSource<RE::Workshop::ItemPlacedEvent>*) override
			{
				OnMain("placed", a_event.placedItem, a_event.workshop, true, OnPlaced);
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		class MovedSink : public RE::BSTEventSink<RE::Workshop::ItemMovedEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::Workshop::ItemMovedEvent& a_event, RE::BSTEventSource<RE::Workshop::ItemMovedEvent>*) override
			{
				OnMain("moved", a_event.movedItem, a_event.workshop, true, OnMoved);
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		class DestroyedSink : public RE::BSTEventSink<RE::Workshop::ItemDestroyedEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::Workshop::ItemDestroyedEvent& a_event, RE::BSTEventSource<RE::Workshop::ItemDestroyedEvent>*) override
			{
				// What the host's store for a friend reads right after its one engine call: only a call on the main thread runs this
				// inside it (one from another thread was never in step with that read).
				if (MainThread::IsMain()) {
					destroyedHere = a_event.objectDestroyed ? a_event.objectDestroyed->GetFormID() : 0;
					// Before the engine's own Budget::RemoveObject, which Workshop::DestroyItem runs right after this event.
					if (a_event.objectDestroyed) {
						CountBeforeEngineRemoves(*a_event.objectDestroyed);
					}
				}
				// A destroyed piece is disabled or deleted by now: judged again only as the same form of the same base.
				OnMain("destroyed", a_event.objectDestroyed, a_event.workshop, false, OnDestroyed);
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		PlacedSink    placedSink;
		MovedSink     movedSink;
		DestroyedSink destroyedSink;

		// The cell the copy belongs in, if it's loaded: the settlement's workbench tells us where.
		RE::TESObjectCELL* CellFor(const Protocol::WorkshopItem& a_item)
		{
			const auto workshop = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.workshop);
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto here = player ? player->GetParentCell() : nullptr;
			if (!here) {
				return nullptr;
			}
			const auto cell = workshop ? workshop->GetParentCell() : nullptr;
			if (!cell) {
				return nullptr;  // its workbench isn't loaded here: the piece waits (it used to land in whatever cell we were in)
			}
			if (cell->IsInterior()) {
				return cell == here ? cell : nullptr;
			}
			return cell->worldSpace == here->worldSpace ? here : nullptr;
		}

		// Whether the exterior cell the piece stands in is attached here. CellFor says only that its workbench (a
		// persistent reference, in memory from anywhere in its worldspace) is in ours: from a town away, what stands at
		// the spot can't be seen (AtSpot walks the attached cells), and a copy made there went over the save's copy, or
		// over a piece of ours, unseen. Two at one spot flicker.
		bool SpotAttached(const Protocol::WorkshopItem& a_item)
		{
			const auto tes = RE::TES::GetSingleton();
			const auto grid = tes ? tes->gridCells : nullptr;
			if (!grid) {
				return false;
			}
			const auto x = WorkshopCells::Grid(a_item.position[0]);
			const auto y = WorkshopCells::Grid(a_item.position[1]);
			for (std::uint32_t i = 0; i < grid->dimension; ++i) {
				for (std::uint32_t j = 0; j < grid->dimension; ++j) {
					const auto gridCell = grid->Get(i, j);
					const auto cell = gridCell ? gridCell->cell : nullptr;
					const auto exterior = cell && cell->IsAttached() ? cell->cellData.exterior : nullptr;
					if (exterior && exterior->cellX == x && exterior->cellY == y) {
						return true;
					}
				}
			}
			return false;
		}

		// The cell a piece stands in, from its workbench's interior or worldspace and its position: what
		// waits there is tried again when that cell attaches. Nowhere if its workbench isn't in this game.
		WorkshopCells::Where WhereOf(const Protocol::WorkshopItem& a_item)
		{
			const auto workshop = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.workshop);
			const auto cell = workshop ? workshop->GetParentCell() : nullptr;
			if (!cell) {
				return {};
			}
			if (cell->IsInterior()) {
				return WorkshopCells::Interior(cell->GetFormID());
			}
			return cell->worldSpace ? WorkshopCells::Exterior(cell->worldSpace->GetFormID(), a_item.position[0], a_item.position[1]) : WorkshopCells::Where{};
		}

		// Where a scrapped piece of the world waits: the cell its reference stands in here, while the
		// reference is in memory (a persistent one, or one whose cell is loaded). Its player may have moved
		// it before scrapping it, and the scrap then tells where they moved it to, maybe cells away, while
		// ours stands where it always stood. Otherwise, where the scrap tells; the scrap waits for its
		// reference too, and is tried again when a cell holding it attaches (TryPendingScrapsIn).
		WorkshopCells::Where WhereScrapped(const Protocol::WorkshopItem& a_item)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.refId);
			const auto cell = ref ? ref->GetParentCell() : nullptr;
			if (!cell) {
				return WhereOf(a_item);
			}
			if (cell->IsInterior()) {
				return WorkshopCells::Interior(cell->GetFormID());
			}
			return cell->worldSpace ? WorkshopCells::Exterior(cell->worldSpace->GetFormID(), ref->data.location.x, ref->data.location.y) : WhereOf(a_item);
		}

		// Where the copy stands, for following its piece (WorkshopApply::Follow); none if it's gone, or in
		// no cell. a_now: looked for under its ID now, whenever Live last missed it (see Live).
		std::optional<WorkshopApply::Standing> StandingOf(const Copy& a_copy, bool a_now = false)
		{
			const auto ref = Live(a_copy, a_now);
			const auto cell = ref ? ref->GetParentCell() : nullptr;
			if (!cell) {
				return std::nullopt;
			}
			WorkshopApply::Standing now;
			if (const auto exterior = !cell->IsInterior() ? cell->cellData.exterior : nullptr) {
				now.cell.emplace(exterior->cellX, exterior->cellY);
			}
			const auto& location = ref->data.location;
			const auto& angle = ref->data.angle;
			now.at = { { location.x, location.y, location.z }, { angle.x, angle.y, angle.z }, ref->refScale / 100.0f };
			// As it is reported: a templated turret's own base is made at runtime, and judged by that one its copy was another object at
			// every report, made again each time (a friend's turret just adopted among them: GitHub #1289, the rig).
			now.base = BaseIdOf(*ref);
			return now;
		}

		// Copies of wires whose shape is set but not drawn yet: the game draws a wire from its shape when its 3D
		// loads, and draws it again only when asked (QueueRebuildBendableSpline), which wants the 3D there.
		struct Unbuilt
		{
			RE::ObjectRefHandle ref;
			Clock::time_point   since;
		};

		std::vector<Unbuilt>   unbuiltWires;
		constexpr auto         UNBUILT_GIVE_UP = std::chrono::seconds(30);
		std::uint32_t          wiresDrawn = 0;

		// Gives the copy of a wire its builder's shape, and has it drawn again.
		void ShapeWire(RE::TESObjectREFR& a_ref, const Protocol::WireShape& a_shape)
		{
			if (!a_ref.extraList) {
				return;
			}
			float       thickness = a_shape.thickness;
			float       slack = a_shape.slack;
			RE::NiPoint3 half{ a_shape.halfExtents[0], a_shape.halfExtents[1], a_shape.halfExtents[2] };
			bool        detached = false;
			a_ref.extraList->SetBendableSplineInfo(&thickness, &slack, &half, &detached);
			unbuiltWires.push_back({ a_ref.GetHandle(), Clock::now() });
		}

		void DrawShapedWires(Clock::time_point a_now)
		{
			const auto tasks = RE::TaskQueueInterface::GetSingleton();
			std::erase_if(unbuiltWires, [&](const Unbuilt& a_wire) {
				const auto ref = a_wire.ref.get();
				if (!ref || !tasks || a_now - a_wire.since > UNBUILT_GIVE_UP) {
					return true;
				}
				if (!ref->Get3D()) {
					return false;
				}
				tasks->QueueRebuildBendableSpline(*ref, false, nullptr);
				++wiresDrawn;
				return true;
			});
		}

		// Moves the copy within its cell to where the report puts it. The reference's place alone moves
		// neither what is drawn nor what collides: the 3D is moved too, and an actor (a turret, a robot)
		// through its character controller. A wire takes its new shape (one of its ends moved).
		void MoveTo(const Copy& a_copy, const Protocol::WorkshopItem& a_item)
		{
			const auto ref = Live(a_copy);
			if (!ref) {
				return;
			}
			if (a_item.wire && IsWire(ref->GetObjectReference())) {
				ShapeWire(*ref, *a_item.wire);
			}
			if (const auto scale = RemoteEdits::ScaleToApply(a_item, ref->refScale / 100.0f)) {  // a friend's message can say any size
				ref->SetScale(*scale);
			}
			const RE::NiPoint3 position{ a_item.position[0], a_item.position[1], a_item.position[2] };
			if (const auto actor = ref->As<RE::Actor>()) {
				actor->SetPosition(position, true);
				actor->SetHeading(a_item.rotation[2]);
			} else {
				ref->SetLocationOnReference(position);
				ref->SetAngleOnReference({ a_item.rotation[0], a_item.rotation[1], a_item.rotation[2] });
				ref->Update3DPosition(true);
				CopyParts::Moved(*ref);
			}
		}

		// TESWorldSpace::GetCellAt(const NiPoint3&): the worldspace's exterior cell at a spot (its grid from x and y), none if the
		// worldspace has not made that cell (1.11.240, read statically: the lookup Workshop::MakeReferenceStatic makes).
		constexpr REL::ID WORLD_CELL_AT{ 2202888 };

		// The exterior cell of a_ref's worldspace at a spot, or none (no worldspace: an interior; or the worldspace has not made it).
		RE::TESObjectCELL* CellAt(const RE::TESObjectREFR& a_ref, const float* a_position)
		{
			const auto from = a_ref.GetParentCell();
			const auto world = from && !from->IsInterior() ? from->worldSpace : nullptr;
			if (!world) {
				return nullptr;
			}
			using cell_at_t = RE::TESObjectCELL* (*)(RE::TESWorldSpace*, const RE::NiPoint3*);
			static REL::Relocation<cell_at_t> cellAt{ WORLD_CELL_AT };
			const RE::NiPoint3                at{ a_position[0], a_position[1], a_position[2] };
			return cellAt(world, &at);
		}

		// Whether the cell a_ref would stand in at a_to can take it (SharedMove::CellReady).
		bool CellReadyFor(const RE::TESObjectREFR& a_ref, const SharedMove::Transform& a_to)
		{
			const auto cell = a_ref.GetParentCell();
			return cell && SharedMove::CellReady(cell->IsInterior(), a_to, [&](const SharedMove::Transform& a_at) {
				const auto there = CellAt(a_ref, a_at.position);
				return there && there->IsAttached();
			});
		}

		std::uint32_t CellIdOf(const RE::TESObjectREFR& a_ref)
		{
			const auto cell = a_ref.GetParentCell();
			return cell ? cell->GetFormID() : 0;
		}

		// Hands a reference over to the exterior cell it stands in now, when that is not the cell it belongs to. Setting a place
		// never does (SetLocationOnReference +513DB0, 2201138, and Actor::SetPosition +C60B50, 2229706, change the position alone).
		// Workshop::MakeReferenceStatic (+38C3B0, 2195055, the last of workshop mode's drop of a moved piece) looks up the
		// worldspace's cell at the piece's new spot and, when it is not the cell the reference is in, hands the reference over with
		// TESObjectREFR::MoveRefToNewSpace(nullptr, worldspace) (+514F80, 2201149). That cell is then the one the reference is
		// drawn, unloaded and saved with. The drop skips actors, but the engine's own move of an actor to a spot (+C61100, 2229712)
		// makes the same call after its SetPosition, so a turret is handed over the same way here. Never into a cell that is not
		// attached: MoveRefToNewSpace would take the reference's 3D and let it go from memory.
		SharedMove::CellStep IntoItsCell(RE::TESObjectREFR& a_ref)
		{
			const auto from = a_ref.GetParentCell();
			if (!from) {
				return SharedMove::CellStep::kNotLoaded;
			}
			const float at[3]{ a_ref.data.location.x, a_ref.data.location.y, a_ref.data.location.z };
			const auto  to = CellAt(a_ref, at);
			const auto  step = SharedMove::JudgeCell(from->IsInterior(), to == from, to && to->IsAttached());
			if (step == SharedMove::CellStep::kHandOver) {
				const RE::NiPointer<RE::TESObjectREFR> held{ &a_ref };  // out of one cell's list before it is in the other's
				const auto                             before = from->GetFormID();
				a_ref.MoveRefToNewSpace(nullptr, from->worldSpace);
				REX::INFO("WorkshopSync: {:08X} moved into the next cell: cell {:08X} -> {:08X} (now {:08X}) at {:.0f} {:.0f} {:.0f}", a_ref.GetFormID(), before, to->GetFormID(),
					CellIdOf(a_ref), at[0], at[1], at[2]);
			} else if (step == SharedMove::CellStep::kNotLoaded) {
				REX::WARN("WorkshopSync: {:08X} stands at {:.0f} {:.0f} {:.0f}, in a cell that isn't loaded here: kept in cell {:08X}", a_ref.GetFormID(), at[0], at[1], at[2], from->GetFormID());
			}
			return step;
		}

		// Moves a piece of the world itself to where the report puts it, and into the cell that spot is in, as the mover's own
		// drop did with theirs (IntoItsCell). An actor is left to its own movement, as that drop leaves it.
		void MoveAcross(const Copy& a_copy, const Protocol::WorkshopItem& a_item)
		{
			MoveTo(a_copy, a_item);
			if (const auto ref = Live(a_copy); ref && !ref->As<RE::Actor>()) {
				IntoItsCell(*ref);
			}
		}

		bool InGraveyard(const RE::TESObjectREFR* a_ref)
		{
			return graveyard.Contains(a_ref->GetFormID());
		}

		// Whether the reference holds anything in our game: its inventory, once our game has made one (the
		// first time anything touches it), is not empty.
		bool HoldsItems(RE::TESObjectREFR* a_ref)
		{
			const auto list = a_ref->inventoryList;
			if (!list) {
				return false;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			return !list->data.empty();
		}

		// What a reference holds, for the log: its stacks and their items.
		std::pair<std::size_t, std::uint64_t> HeldCount(RE::TESObjectREFR* a_ref)
		{
			std::pair<std::size_t, std::uint64_t> held{};
			const auto list = a_ref->inventoryList;
			if (!list) {
				return held;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				++held.first;
				held.second += entry.GetCount();
			}
			return held;
		}

		// ---- Power: no grid names a copy (see WorkshopPower) ----------------------------------------------
		//
		// The game's own functions, found in 1.11.240 (their names from the game's symbols of an earlier version, where
		// the same code sits 0x1000 lower):

		// The default object WorkshopBlockInteractionKeyword's keyword (a BGSKeyword*): workshop mode won't pick a
		// reference that has it (Workshop's pick test, 2195179, which the picker 2195312 asks), so it can't be wired,
		// stored, scrapped or moved there.
		constexpr REL::ID BLOCK_INTERACTION_KEYWORD{ 0, 0, 4797360 };
		// Workshop::ExtraData::RemoveItem(TESObjectREFR&): takes the reference off the workbench's power grids (its
		// links with it), as scrapping it does (Workshop::FinishDestroyItem).
		constexpr REL::ID REMOVE_GRID_ITEM{ 0, 0, 2194997 };
		// SplineUtils::DisconnectSpline(TESObjectREFR&): takes the reference out of the power links (ExtraPowerLinks) of
		// everything it is linked to, and drops its own; for a wire, what scrapping it does.
		constexpr REL::ID DISCONNECT_SPLINE{ 750682, 2195074, 2195074 };
		// Workshop::IsPowered(TESObjectREFR&): whether a workshop item of a workbench is powered (a generator: whether
		// it makes power).
		constexpr REL::ID IS_POWERED{ 0, 0, 2194916 };
		// The power handler (TESObjectREFR&, bool off), +38F0A0: what a grid runs on each piece it powers or no longer powers
		// (+3A8EB0, +3A8D20). For a piece with WorkshopCanBePowered: the scripts' OnPowerOn or OnPowerOff, "Powered" or
		// "Unpowered" to its graph, and its light switched. It reads no grid.
		constexpr REL::ID POWER_HANDLER{ 2195089 };
		// PowerUtils::ItemGeneratesPower(TESObjectREFR&): its power generated (an actor value) is above 0.
		constexpr REL::ID ITEM_GENERATES_POWER{ 0, 0, 2195079 };
		// TESObjectLIGH::SwitchLight(TESObjectREFR&, bool off): the lights of a reference's 3D on or off (a LIGH's own, or one in a
		// model), as the game's own powering does for every piece (the power handler, 2195089, passes the "off" it fires PowerOffEvent for).
		// What it does is decided by whether the reference has its light (ExtraLight) when it is called, and done later, by a
		// task (0x7A) the game runs in a frame after ours: with "off" and a light, the light is removed (+5003E0); otherwise, with
		// 3D and no light, one is made (+500260, through the light maker), "off" or not. In the game's own powering that make
		// is harmless, as the light maker asks Workshop::IsPowered first; for our copies it asks litCopies (LightPoweredHook).
		constexpr REL::ID SWITCH_LIGHT{ 0, 0, 2198253 };
		// A reference's conveyor belt (BGSConveyorBelt::ConveyorBelt, kind 2 of its init actions, ExtraInitActions), as
		// Papyrus's conveyor natives use it (ObjectReference.ConveyorBeltOn, IsConveyorBeltOn: 1.11.240's script functions
		// jump straight to these). The find (+259210) gives the belt or null; running (+259170) whether it has one that runs;
		// set (+259120) sets it running or stopped (through +259D90: its flag, and its surface velocity on the 3D's belt
		// node), true if it has one. Nothing but Papyrus calls the set: the power handler (2195089) never touches a belt.
		constexpr REL::ID FIND_CONVEYOR_BELT{ 2189355 };
		constexpr REL::ID CONVEYOR_BELT_RUNS{ 2189353 };
		constexpr REL::ID SET_CONVEYOR_BELT{ 2189352 };

		bool                     blockCopies = true;  // dev (wspower block off): copies can be picked, to try the repair
		std::uint32_t            copiesBlocked = 0;
		WorkshopPower::Counts    untied;              // copies found tied into our power, and what became of them
		std::uint32_t            wiresUntied = 0;     // wires of ours strung to a copy, removed with it
		std::uint32_t            audits = 0;
		std::uint32_t            stuckWarned = 0;
		RefSet                   retired;            // copies switched off and kept: the game kept them tied in
		RefSet                   keptTied;           // copies an audit could not take off: the session's audit tries them no more
		std::uint32_t            auditSkips = 0;     // ... skipped by it since
		std::set<std::uint32_t>  powerBenches;       // workbenches seen in loaded cells, and ones a copy was linked to
		std::uint64_t            frameNumber = 0;
		std::uint64_t            gridNamedFrame = ~0ull;
		std::unordered_set<std::uint32_t> gridNamed;  // what the benches' grids name, as of gridNamedFrame

		// A friend's own pieces at the host's settlements, put away for the session (PutAway.h), and the ones of ours that were
		// kept as our own in this session (the host was away): they stand.
		PutAway::Away             putAway;
		std::map<std::uint32_t, SharedWorkshop::KeptAs> keptOwnPieces;  // ...with how each stood when it was kept (KeptStateOf)
		bool                      putAwayNoted = false;  // the HUD note on the first put-away of the session was shown
		Clock::time_point         nextPutAway{};
		std::uint64_t             putAwayShown = 0;  // pieces shown again (leaving, a workbench the host lost)
		std::uint64_t             putAwayDone = 0;   // calls to cull and switch a piece's collision off

		// ...and our own settlers made at run time there (PutAway::Settlers): disabled for the session, each with its handle. The
		// lock guards both: a save's work, a cell's detach event and a script's Disable may come off the main thread. Never held
		// while the engine is called to disable or enable one.
		PutAway::Settlers                                      settlersAway;
		std::unordered_map<std::uint32_t, RE::ObjectRefHandle> settlersAwayHandles;
		std::mutex                                             settlersAwayLock;
		Clock::time_point                                      nextSettlersAway{};
		bool                                                   settlersAwayReady = false;  // the Disable hook and the detach sink are in (InstallSettlersAway)
		bool                                                   settlersLandingPosted = false;  // SettlersLandingCheck is posted (the lock)
		std::uint64_t settlersPutAway = 0, settlersAgain = 0, settlersShownAgain = 0, settlersWaits = 0, settlersSaved = 0;
		std::uint64_t settlersGameDisabled = 0, settlersLeftGames = 0, settlersDetached = 0, settlersGuarded = 0;
		std::unordered_set<std::uint32_t> settlersTemporarySeen;  // ours there but temporary references: left standing (logged once each)
		std::unordered_set<std::uint32_t> settlersDroppedSeen;    // ...with dropped items a disable would delete (the same)
		std::unordered_set<std::uint32_t> settlersSwitchesSeen;   // ...with others switched on and off with them (the same)
		PutAway::Holds                    settlersHolds;          // our own hold on each, so none turns temporary. Main thread
		std::unordered_map<std::uint32_t, std::pair<RE::ObjectRefHandle, std::uint32_t>> settlersHeldRefs;  // ...its reference and the owner's id. Main thread
		std::uint64_t                     settlersRefused = 0;    // left standing: the engine didn't keep them for us
		PutAway::RobotsBefore             robotsBefore;           // our robots there from before the session. Main thread
		std::uint64_t                     robotsPutAway = 0, turretsPutAway = 0, animalsPutAway = 0;  // of settlersPutAway
		PutAwayCount::Due                 settlersRecounts;        // workbenches to recount once what we did there has landed. Main thread
		bool                              settlersRecountPosted = false;  // SettlersRecountCheck is posted. Main thread
		std::uint64_t                     settlersRecounted = 0;   // recounts asked for so
		std::atomic<std::uint64_t>        settlersCounted{ 0 };    // times one put away was added to a recount (any thread)
		std::unordered_map<std::uint32_t, Clock::time_point> settlersGameDisabling;  // the game's Disable calls lately (the lock)

		// Gives a copy the keyword that keeps workshop mode from picking it. Saved with the copy, so one left in a save
		// (a crash) stays out of reach too.
		void BlockInteraction(RE::TESObjectREFR& a_copy)
		{
			static Runtime::Relocation<RE::BGSKeyword**> keyword{ BLOCK_INTERACTION_KEYWORD };
			if (!blockCopies || !*keyword) {
				return;
			}
			if (!static_cast<const RE::IKeywordFormBase&>(a_copy).HasKeyword(*keyword)) {
				a_copy.AddKeyword(*keyword);
				++copiesBlocked;
			}
		}

		bool Blocked(const RE::TESObjectREFR& a_ref)
		{
			static Runtime::Relocation<RE::BGSKeyword**> keyword{ BLOCK_INTERACTION_KEYWORD };
			return *keyword && static_cast<const RE::IKeywordFormBase&>(a_ref).HasKeyword(*keyword);
		}

		RE::Workshop::ExtraData* WorkshopDataOf(const RE::TESObjectREFR* a_bench)
		{
			return a_bench && a_bench->extraList ? a_bench->extraList->GetByType<RE::Workshop::ExtraData>() : nullptr;
		}

		std::vector<WorkshopPower::Grid> GridsOf(const RE::TESObjectREFR* a_bench)
		{
			std::vector<WorkshopPower::Grid> grids;
			const auto                       data = WorkshopDataOf(a_bench);
			if (!data) {
				return grids;
			}
			for (const auto grid : data->powerGrid) {
				if (!grid) {
					continue;
				}
				auto& out = grids.emplace_back();
				for (const auto& node : grid->adjacencyMap) {
					out.nodes.push_back(node.first);
					if (node.second) {
						for (const auto& link : *node.second) {
							out.edges.push_back({ node.first, link.connection, link.connector });
						}
					}
				}
				for (const auto id : grid->currentlyPowered) {
					out.powered.push_back(id);
				}
			}
			return grids;
		}

		bool GridsName(const RE::TESObjectREFR* a_bench, std::uint32_t a_id)
		{
			for (const auto& grid : GridsOf(a_bench)) {
				if (std::ranges::binary_search(WorkshopPower::Named(grid), a_id)) {
					return true;
				}
			}
			return false;
		}

		// The workbenches to look at: those seen, and those our copies are linked to (noted for good: one let go of may
		// still name it). With workshop data or without: one where workshop mode was never used has none, and lists its pieces all the same.
		std::vector<RE::TESObjectREFR*> NotedBenches()
		{
			std::vector<std::uint32_t> copyList;
			{
				std::scoped_lock l{ copyIdsLock };
				copyList = copyIds.Ids();
			}
			for (const auto id : copyList) {
				const auto copy = SaveGuard::LookUp<RE::TESObjectREFR>(id);
				if (const auto bench = copy ? BenchOf(*copy) : nullptr) {
					powerBenches.insert(bench->GetFormID());
				}
			}
			std::vector<RE::TESObjectREFR*> benches;
			for (const auto id : powerBenches) {
				if (const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(id)) {
					benches.push_back(bench);
				}
			}
			return benches;
		}

		// ... those with workshop data, which holds their power grids.
		std::vector<RE::TESObjectREFR*> PowerBenches()
		{
			auto benches = NotedBenches();
			std::erase_if(benches, [](const auto a_bench) { return !WorkshopDataOf(a_bench); });
			return benches;
		}

		const std::unordered_set<std::uint32_t>& GridNamed()
		{
			if (gridNamedFrame != frameNumber) {
				gridNamedFrame = frameNumber;
				gridNamed.clear();
				for (const auto bench : PowerBenches()) {
					for (const auto& grid : GridsOf(bench)) {
						const auto named = WorkshopPower::Named(grid);
						gridNamed.insert(named.begin(), named.end());
					}
				}
			}
			return gridNamed;
		}

		bool HasPowerLinks(const RE::TESObjectREFR& a_ref)
		{
			const auto links = a_ref.extraList ? a_ref.extraList->GetByType<RE::ExtraPowerLinks>() : nullptr;
			return links && !links->powerLinks.empty();
		}

		// The game, as WorkshopPower asks it about our copies.
		// The handle of the reference that has this ID now, 0 for none (RefSet).
		std::uint32_t HandleOf(std::uint32_t a_id)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			return ref ? ref->GetHandle().get_handle() : 0;
		}

		struct PowerEngine
		{
			WorkshopPower::Links LinksOf(std::uint32_t a_id)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
				if (!ref) {
					return {};
				}
				return { GridNamed().contains(a_id), HasPowerLinks(*ref), BenchOf(*ref) != nullptr };
			}

			// Off its grids (the workbench's own removal), its wires (disconnected; ours removed, and reported scrapped
			// so the friend's copy of the wire goes too), any power link left (a piece snapped on), and its workbench.
			void Detach(std::uint32_t a_id)
			{
				const RE::NiPointer<RE::TESObjectREFR> copy{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!copy) {
					return;
				}
				using remove_t = void (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&);
				using disconnect_t = void (*)(RE::TESObjectREFR&);
				static Runtime::Relocation<remove_t>     removeItem{ REMOVE_GRID_ITEM };
				static Runtime::Relocation<disconnect_t> disconnect{ DISCONNECT_SPLINE };
				const auto                           bench = BenchOf(*copy);
				if (bench) {
					powerBenches.insert(bench->GetFormID());
				}
				for (const auto other : PowerBenches()) {
					if (GridsName(other, a_id)) {
						removeItem(WorkshopDataOf(other), *copy);
					}
				}
				for (const auto& wire : WiresOf(*copy)) {
					disconnect(*wire);
					if (!WorkshopSync::IsCopy(wire.get()) && !wire->IsDeleted()) {
						const auto wireBench = BenchOf(*wire);
						ReportRef(wire.get(), wireBench ? wireBench : bench, Protocol::WorkshopOp::kScrapped);
						// Off every grid that names it, its budget and its workbench before it is buried: buried, its record goes
						// with it, and its id is handed out again once its form is gone, so a grid still naming it would name a
						// stranger (what Retire keeps from happening for a copy).
						Unbuild(*wire, wireBench ? wireBench : bench, true);
						Bury(*wire);
						++wiresUntied;
					}
				}
				if (HasPowerLinks(*copy)) {
					disconnect(*copy);
				}
				UnlinkFromBench(*copy);
				gridNamedFrame = ~0ull;  // the grids changed
				REX::WARN("WorkshopSync: copy {:08X} was tied into our power (workbench {:08X}): taken off its grid, wires and workbench", a_id, bench ? bench->GetFormID() : 0);
			}

			void Delete(std::uint32_t a_id)
			{
				if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id)) {
					Bury(*ref);
				}
			}

			// Switched off and kept, never deleted: the grid that still names it names it, not whatever would be given
			// its ID next.
			void Retire(std::uint32_t a_id)
			{
				if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id)) {
					ref->Disable();
				}
				retired.Add(a_id, HandleOf(a_id));
				REX::WARN("WorkshopSync: copy {:08X} is still tied into our power after taking it off: switched off and kept, not deleted", a_id);
			}

			std::vector<WorkshopPower::Grid> Grids()
			{
				std::vector<WorkshopPower::Grid> all;
				for (const auto bench : PowerBenches()) {
					auto grids = GridsOf(bench);
					all.insert(all.end(), std::make_move_iterator(grids.begin()), std::make_move_iterator(grids.end()));
				}
				return all;
			}

			// Our copies, and those waiting in the graveyard to be deleted (saved too, if a save comes first).
			std::vector<std::uint32_t> Copies()
			{
				std::vector<std::uint32_t> ids;
				{
					std::scoped_lock l{ copyIdsLock };
					ids = copyIds.Ids();
				}
				std::erase_if(ids, [](std::uint32_t a_id) {
					const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
					return ref && !WorkshopSync::IsCopy(ref);  // another reference has a lost copy's ID
				});
				for (const auto& copy : graveyard) {
					if (copy.id != 0) {
						ids.push_back(copy.id);
					}
				}
				return ids;
			}

			bool IsCopy(std::uint32_t a_id)
			{
				if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id)) {
					return WorkshopSync::IsCopy(ref) || InGraveyard(ref);
				}
				std::scoped_lock l{ copyIdsLock };
				return copyIds.Has(a_id);
			}
		};

		// Looks for copies tied into our power, and takes them off (see WorkshopPower::Audit).
		void AuditPower(std::string_view a_when)
		{
			++audits;
			PowerEngine engine;
			const auto  before = untied.found;
			// Every 2 s in a session, a copy the game kept tied in before is not taken off again (its grid and wires
			// re-run each time, to no end); before a save, and by hand, every copy is tried.
			const bool  session = a_when == "session";
			const auto  stuck = WorkshopPower::Audit(engine, untied, [&](std::uint32_t a_id) {
				const auto handle = HandleOf(a_id);
				const bool skip = session && (keptTied.Has(a_id, handle) || retired.Has(a_id, handle));
				auditSkips += skip;
				return skip;
			});
			for (const auto id : stuck) {
				keptTied.Add(id, HandleOf(id));
			}
			if (untied.found != before) {
				REX::WARN("WorkshopSync: {}: {} copies were tied into our power; {} still are", a_when, untied.found - before, stuck.size());
			}
			if (!stuck.empty() && stuckWarned++ < 8) {
				REX::WARN("WorkshopSync: {}: copy {:08X} stays tied into our power; it won't be deleted", a_when, stuck.front());
			}
			AuditStrays(a_when);  // the shared workshop's: nothing in-session of ours the host took over stays on a grid
		}

		WorkshopApply::Kind KindOf(RE::TESObjectREFR* a_ref)
		{
			if (a_ref->As<RE::Actor>()) {
				return WorkshopApply::Kind::kActor;
			}
			const auto base = a_ref->GetObjectReference();
			return base && base->Is(RE::ENUM_FORM_ID::kCONT) ? WorkshopApply::Kind::kContainer : WorkshopApply::Kind::kOther;
		}

		// Deletes a copy. What we kept in a copy of a friend's container comes to us first: it would have
		// gone with the copy (their scrap, a move to another cell, or the session ending). Only a
		// container's (WorkshopApply::Rescues): a turret or a robot holds its own gear. a_why says, in the log, what removed it.
		// a_heir: the copy kept of the same piece (made again, or kept beside a leftover): what we kept goes into it instead,
		// where our player left it, if it still stands as one of our copies; else to the pockets as before.
		RE::TESObjectREFR* HeirOf(std::uint32_t a_heir, const RE::TESObjectREFR* a_going)
		{
			const auto heir = a_heir != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(a_heir) : nullptr;
			return heir && heir != a_going && !heir->IsDeleted() && !heir->IsDisabled() && IsCopy(heir) && KindOf(heir) == WorkshopApply::Kind::kContainer ? heir : nullptr;
		}

		// The parts a copy's script placed at it (CopyParts), as TakeAway asks for them.
		RE::TESObjectREFR* PieceOfPart(RE::TESObjectREFR& a_ref);  // defined with the presses, below

		struct CopyPartsEngine
		{
			std::vector<RE::NiPointer<RE::TESObjectREFR>> Of(RE::TESObjectREFR& a_copy)
			{
				return CopyParts::Of(a_copy, [&](RE::TESObjectREFR& a_ref) { return PieceOfPart(a_ref) == &a_copy; });
			}
			void Unlink(RE::TESObjectREFR& a_copy, const RE::NiPointer<RE::TESObjectREFR>& a_part) { CopyParts::Unlink(a_copy, *a_part); }
			void Bury(const RE::NiPointer<RE::TESObjectREFR>& a_part) { WorkshopSync::Bury(*a_part); }
		};

		// Whether a copy may be deleted now (DeferredDelete::Safe): its 3D is in, and its script isn't placing parts, which are
		// in too.
		bool SafeToDelete(RE::TESObjectREFR& a_ref, Clock::time_point a_now, Clock::duration a_age)
		{
			if (copyParts.Placing(a_ref.GetFormID(), a_now)) {
				return false;
			}
			CopyPartsEngine engine;
			return DeferredDelete::Safe(a_ref.Get3D() != nullptr && std::ranges::all_of(engine.Of(a_ref), [](const auto& a_part) { return a_part->Get3D() != nullptr; }), a_age);
		}

		void DeleteNow(RE::TESObjectREFR* a_ref, const char* a_why, std::uint32_t a_heir)
		{
			CopyPartsEngine partsEngine;
			if (const auto parts = CopyParts::TakeAway(partsEngine, *a_ref); parts > 0) {
				copyPartsGone += static_cast<std::uint32_t>(parts);
				REX::INFO("WorkshopSync: copy {:08X} goes ({}): the {} parts its script placed go first", a_ref->GetFormID(), a_why, parts);
			}
			// A copy of a container someone built shows the session's loot of the piece (BuiltHolders): that is in the piece,
			// in its builder's game, and comes out first. Only what our player kept in it beyond that comes to them.
			// When that can't be known (the save's record didn't read), nothing in it goes to them: a lost thing of theirs
			// rather than the session's loot had twice (WorldSync says so in the log).
			const bool known = KindOf(a_ref) != WorkshopApply::Kind::kContainer || WorldSync::CopyGoing(a_ref->GetFormID());
			if (known && WorkshopApply::Rescues(KindOf(a_ref), HoldsItems(a_ref), Blocked(*a_ref) && !IsWorkshopObject(a_ref))) {
				// Said whole every time: what a copy held going into the pockets is what a player sees as their stash moving
				// into their inventory, and which way it came is what tells a fault from a scrap.
				const auto [stacks, items] = HeldCount(a_ref);
				const auto base = a_ref->GetObjectReference();
				const auto cell = a_ref->GetParentCell();
				// A move between two of our copies is no move of the player's: WorldSync reports none (only moves to or from our
				// player, or at a workbench), so the session's loot isn't had twice; what is the book's came out above.
				if (const auto heir = HeirOf(a_heir, a_ref)) {
					REX::INFO("WorkshopSync: copy {:08X} (base {:08X}, cell {:08X}) goes ({}); what it held went into the copy kept of its piece, {:08X}: {} stacks, {} items",
						a_ref->GetFormID(), base ? base->GetFormID() : 0, cell ? cell->GetFormID() : 0, a_why, heir->GetFormID(), stacks, items);
					InventoryStacks::MoveAll(a_ref, heir);  // there and then: the copy is deleted below
					++itemsHandedOn;
				} else {
					REX::INFO("WorkshopSync: copy {:08X} (base {:08X}, cell {:08X}) goes ({}); what it held went to the player: {} stacks, {} items{}",
						a_ref->GetFormID(), base ? base->GetFormID() : 0, cell ? cell->GetFormID() : 0, a_why, stacks, items,
						a_heir != 0 ? std::format(" (the copy kept, {:08X}, is gone)", a_heir) : std::string{});
					InventoryStacks::MoveAll(a_ref, RE::PlayerCharacter::GetSingleton());  // there and then: the copy is deleted below
					Hud::Notify(Text::Get("workshop.rescued"));
					++itemsRescued;
				}
			}
			// Taken off our power grid first if it is on one; one the game keeps on it is never deleted.
			PowerEngine engine;
			WorkshopPower::Remove(engine, a_ref->GetFormID(), untied);
		}

		// Every copy that goes is deleted here (Remove, the graveyard's sweep, a save's copies after a load), so its scripts'
		// cleanup is run here first: a copy whose bound scripts hold the settlement's bookkeeping script gets its
		// HandleDeletion queued, as the game's scrap calls it, and the furniture markers and damage helper its scripts placed
		// in our game go with it (CopyCleanupRules). One the game keeps tied into our power is switched off and kept, not
		// deleted (Retire): its markers go all the same.
		void Delete(RE::TESObjectREFR* a_ref, const char* a_why, std::uint32_t a_heir = 0)
		{
			CopyCleanup::Remove(*a_ref, [&] { DeleteNow(a_ref, a_why, a_heir); });
		}

		// Into the graveyard, once (WorkshopGraveyard::List::Admit: a copy removed again waits once, its newer entry in place).
		void Bury(const Copy& a_copy)
		{
			if (a_copy.id != 0) {
				graveyard.Admit(a_copy);
			}
		}

		// Deletes the copy now, or once it is safe to; one whose cell isn't loaded (no reference under its ID now) waits in the
		// graveyard until it is, and goes then (Frame in a session, Sweep out of one): leaving the session, or a friend's
		// scrap, deletes it even if we were elsewhere.
		void Remove(Copy& a_copy, const char* a_why)
		{
			const bool known = static_cast<bool>(a_copy.ref.get());
			const auto ref = Live(a_copy);
			if (!ref) {
				Bury(a_copy);
				return;
			}
			if (!known) {
				a_copy.placedAt = Clock::now();  // made again with its cell just now: its 3D may still be loading (DeferredDelete)
			}
			if (SafeToDelete(*ref, Clock::now(), Clock::now() - a_copy.placedAt)) {
				Delete(ref.get(), a_why, a_copy.heir);
			} else {
				Bury(a_copy);
			}
		}

		// Deletes what waits in the graveyard once it may be: its 3D in, or long enough after it was placed, or made again
		// with its cell. One whose cell isn't loaded waits for it (until a load, which lets the graveyard go).
		Clock::time_point nextGraveyardLook{};

		void SweepGraveyard(Clock::time_point a_now)
		{
			if (graveyard.empty() || a_now < nextGraveyardLook) {
				return;
			}
			nextGraveyardLook = a_now + std::chrono::milliseconds(250);  // those whose cell isn't loaded are looked up by ID
			graveyard.EraseIf([&](Copy& a_copy) {
				if (a_copy.id == 0) {
					return true;
				}
				const bool known = static_cast<bool>(a_copy.ref.get());
				const auto ref = Live(a_copy);
				if (!ref) {
					return false;
				}
				if (!known) {
					a_copy.placedAt = a_now;  // its cell just loaded again: waited for like a copy just placed
				}
				if (IsCopy(ref.get())) {
					return true;  // its ID is a copy we keep now (given out again after all): not this one any more
				}
				if (!SafeToDelete(*ref, a_now, a_now - a_copy.placedAt)) {
					return false;
				}
				Delete(ref.get(), "buried earlier, its cell back", a_copy.heir);
				return true;
			});
		}

		// A real workshop object of this game: a piece built here, linked to its workbench as one of its workshop items (a
		// plain copy never is: the power audit unlinks any the game links), or a workbench (the workshop's own extra data,
		// which only a workbench carries: alone, it let our built pieces pass for copies).
		bool IsWorkshopObject(const RE::TESObjectREFR* a_ref)
		{
			return BenchOf(*a_ref) != nullptr || (a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kWorkshop));
		}

		// ---- The copies a save holds (SavedCopies.h) ---------------------------------------------------------------------
		//
		// Each save's co-save record names the copies it may hold; after its load each is removed as its cell loads, out of a
		// session, the way a session's end removes a copy: a friend's save keeps nothing of the host's settlement.
		SavedCopies::Book                savedCopies;            // the loaded save's, not settled yet (main thread)
		std::mutex                       savedCopiesLock;
		std::vector<SavedCopies::Entry>  savedCopiesRead;        // the record a load read, until the load's end takes it (under the lock)
		std::vector<std::uint8_t>        savedCopiesRecord;      // the record for the save under way, made before it (under the lock)
		Clock::time_point                nextSavedCopiesLook{};
		// When the session's building last came to us: the session began, our world loaded, or a report arrived (see
		// SavedCopies::SessionMayClaim). Nanosecond ticks of the steady clock; the reports come in on another thread than the frame.
		std::atomic<std::int64_t>        claimInputAt{ 0 };
		constexpr auto                   SAVED_COPIES_LOOK_INTERVAL = std::chrono::seconds(1);
		std::uint32_t                    savedCopiesSaid = 0;    // removals said in the log (the first few of a run)

		struct SavedCopiesEngine
		{
			bool inSession = false;  // welcomed: the session's reports may claim the copies (SavedCopies::Claimable)

			SavedCopies::Found Find(const SavedCopies::Entry& a_entry)
			{
				const auto form = RE::TESForm::GetFormByID(a_entry.id);
				if (!form) {
					// Nothing in memory under the id: a reference whose cell isn't loaded still has its record of changes; with
					// none, the save holds nothing under it (removed before the save was written, or never written).
					return SaveGuard::HasRecord(a_entry.id) ? SavedCopies::Found::kAbsent : SavedCopies::Found::kGone;
				}
				const auto ref = form->As<RE::TESObjectREFR>();
				if (!ref) {
					return SavedCopies::Found::kOther;
				}
				if (ref->IsDeleted()) {
					return SavedCopies::Found::kGone;
				}
				if (IsCopy(ref) || InGraveyard(ref)) {
					return SavedCopies::Found::kKept;
				}
				if (BaseIdOf(*ref) != a_entry.base || !Blocked(*ref) || IsWorkshopObject(ref) || Drops::IsCopyRef(a_entry.id)) {
					return SavedCopies::Found::kOther;
				}
				// The cell look (Frame) lets what waits for a cell that attached into line; until it has seen this one, and while a
				// report still waits near it, the session may claim the copy (SavedCopies::Claimable).
				const auto cell = ref->GetParentCell();
				if (!cell) {
					return SavedCopies::Found::kAbsent;
				}
				WorkshopCells::Where where = WorkshopCells::Interior(cell->GetFormID());
				if (!cell->IsInterior()) {
					where = cell->worldSpace ? WorkshopCells::Exterior(cell->worldSpace->GetFormID(), ref->data.location.x, ref->data.location.y) : WorkshopCells::Where{};
				}
				return SavedCopies::Claimable(inSession, CellLooked(cell->GetFormID()), !inbox.Pending().Near(where).empty());
			}

			bool Ready(const SavedCopies::Entry& a_entry, Clock::duration a_seen)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_entry.id);
				// A save made while the script placed its parts runs it on from there: those come first (CopyParts).
				if (ref && a_seen < CopyParts::PLACING_AT_MOST && CopyParts::Carries(ref->GetObjectReference())) {
					return false;
				}
				return ref && SafeToDelete(*ref, Clock::now(), a_seen);
			}

			void Remove(const SavedCopies::Entry& a_entry)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_entry.id) };
				if (!ref) {
					return;
				}
				if (savedCopiesSaid < 32) {
					++savedCopiesSaid;
					const auto cell = ref->GetParentCell();
					REX::INFO("WorkshopSync: copy {:08X} (base {:08X}, cell {:08X}) a save held, which no session keeps: removed", a_entry.id, a_entry.base,
						cell ? cell->GetFormID() : 0);
				}
				Delete(ref.get(), "a save's, no session keeps it");  // a container's contents to the player, off our power if the game tied it in, buried
			}
		};

		// Looks at what the loaded save's record named, once a second, in the world (not between worlds). a_mayClaim: the session's
		// reports may still find the copies the save held (FindExisting; SavedCopies::SessionMayClaim); none is removed then.
		// a_inSession: welcomed, so a copy whose cell's reports haven't been tried yet is left too (SavedCopies::Claimable).
		void LookAtSavedCopies(Clock::time_point a_now, bool a_mayClaim, bool a_inSession)
		{
			if (savedCopies.Empty() || a_now < nextSavedCopiesLook) {
				return;
			}
			nextSavedCopiesLook = a_now + SAVED_COPIES_LOOK_INTERVAL;
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->GetParentCell() || Hud::LoadingScreenUp()) {
				return;
			}
			SavedCopiesEngine engine{ .inSession = a_inSession };
			if (const auto removed = savedCopies.Look(engine, a_mayClaim, a_now); removed > 0) {
				REX::INFO("WorkshopSync: {} copies a save held removed ({} still to find)", removed, savedCopies.Size());
			}
		}

		// What the game has under a buried id now (BuriedPieces::Facts).
		BuriedPieces::Facts BuriedFacts(const BuriedPieces::Entry& a_entry)
		{
			BuriedPieces::Facts facts;
			const auto          form = RE::TESForm::GetFormByID(a_entry.id);
			if (!form) {
				facts.hasRecord = SaveGuard::HasRecord(a_entry.id);
				return facts;
			}
			facts.present = true;
			const auto ref = form->As<RE::TESObjectREFR>();
			if (!ref) {
				return facts;  // a form of another kind (base 0): the id is not ours any more
			}
			const auto base = ref->GetObjectReference();
			facts.base = base ? base->GetFormID() : 0;
			facts.deleted = ref->IsDeleted();
			facts.ours = IsCopy(ref) || InGraveyard(ref) || IsWorkshopObject(ref) || Drops::IsCopyRef(a_entry.id);
			const RE::NiPoint3 at{ a_entry.at[0], a_entry.at[1], a_entry.at[2] };
			facts.fromSpot = ref->data.location.GetDistance(at);
			facts.has3D = ref->Get3D() != nullptr;
			return facts;
		}

		// The references buried this session (buriedBook), looked at once a second, and at once when Frame's look at the cells
		// finds new ones attached (the cell's load is what makes a buried one again from a record its unload wrote): one back
		// alive, where it was buried and nobody's piece, is buried again once its 3D is in (DeferredDelete::Safe). Main thread.
		void LookAtBuried(Clock::time_point a_now, bool a_cellsAttached)
		{
			if (buriedBook.Size() == 0 || (!a_cellsAttached && a_now < nextBuriedLook)) {
				return;
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->GetParentCell() || Hud::LoadingScreenUp()) {
				return;  // in the world, not between worlds
			}
			nextBuriedLook = a_now + BURIED_LOOK_INTERVAL;
			for (const auto& [entry, verdict] : buriedBook.Check(BuriedFacts, a_now, [](const BuriedPieces::Entry& a_forgot) { SaveGuard::ReleaseBuried(a_forgot.id); })) {
				if (verdict == BuriedPieces::Verdict::kGiveUp) {
					++reburyGivenUp;
					REX::WARN("WorkshopSync: {:08X} (base {:08X}) came back alive again after {} burials; left as it is, kept out of saves by SaveGuard", entry.id, entry.base,
						entry.burials);
					continue;
				}
				if (verdict != BuriedPieces::Verdict::kBuryAgain) {
					continue;  // its 3D still loading: buried once that is safe
				}
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(entry.id) };
				const auto                             base = ref ? ref->GetObjectReference() : nullptr;
				if (!ref || !base || base->GetFormID() != entry.base || ref->IsDeleted()) {
					continue;
				}
				++reburied;
				REX::INFO("WorkshopSync: {:08X} (base {:08X}), buried this session, is back alive at {:.0f} {:.0f} {:.0f} (its cell made it again from a record): buried again ({} of {})",
					entry.id, entry.base, ref->data.location.x, ref->data.location.y, ref->data.location.z, entry.burials, BuriedPieces::MAX_BURIALS);
				// Off every grid that names it, its power links and any workbench first, as every other burial is (DESIGN rule 3):
				// its cell made it again from a record, and the engine may have tied it in since; once its form is gone and the id
				// handed out again, a grid still naming it would name a stranger. Never counted in a budget: left alone.
				const auto bench = BenchOf(*ref);
				Unbuild(*ref, bench, false);
				Bury(*ref);
			}
		}

		// The first reference made at runtime of the item's base at its spot, still standing (not one deleted already,
		// waiting for the save to drop it), none of our copies, that a_pick takes.
		template <class Pick>
		RE::TESObjectREFR* AtSpot(const Protocol::WorkshopItem& a_item, Pick a_pick, bool a_copies = false)
		{
			const auto tes = RE::TES::GetSingleton();
			if (!tes) {
				return nullptr;
			}
			RE::TESObjectREFR* found = nullptr;
			const RE::NiPoint3 at{ a_item.position[0], a_item.position[1], a_item.position[2] };
			tes->ForEachReferenceInRange(at, ADOPT_RADIUS, [&](RE::TESObjectREFR* a_ref) {
				if (a_ref && BaseIdOf(*a_ref) == a_item.base && (a_ref->GetFormID() >> 24) == 0xFF && !a_ref->IsDisabled() && !a_ref->IsDeleted() && IsCopy(a_ref) == a_copies &&
					!InGraveyard(a_ref) && !Drops::IsCopyRef(a_ref->GetFormID()) && a_pick(a_ref)) {
					found = a_ref;
					return RE::BSContainer::ForEachResult::kStop;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return found;
		}

		// A copy left in this save by an earlier session: the same object at the same spot (taken over, a deleted one would
		// be removed twice), and none of ours.
		RE::TESObjectREFR* FindExisting(const Protocol::WorkshopItem& a_item)
		{
			return AtSpot(a_item, [](RE::TESObjectREFR* a_ref) { return !IsWorkshopObject(a_ref); });
		}

		bool PutAwayEligibleHere(RE::TESObjectREFR& a_ref);
		bool TurretYields(RE::TESObjectREFR& a_ref);  // ...and for a turret (PutAway::Yields)

		// A piece of ours, the same object, at the friend's piece's spot: their save and ours share a past.
		bool OursAt(const Protocol::WorkshopItem& a_item)
		{
			// (a piece put away for the session, or one that would be once the host's copy stands over it, is not ours standing for
			// the host's: the copy is made over it, and covers it)
			return AtSpot(a_item, [](RE::TESObjectREFR* a_ref) { return BenchOf(*a_ref) != nullptr && !putAway.Has(a_ref->GetFormID()) && !PutAwayEligibleHere(*a_ref) && !TurretYields(*a_ref); }) != nullptr;
		}

		// One of our copies of a friend's piece, the same object, near the spot: WorkshopApply::TwinOf's quick look, before it
		// asks whose copy it is and whether it stands just so.
		bool CopyAt(const Protocol::WorkshopItem& a_item)
		{
			return AtSpot(a_item, [](RE::TESObjectREFR*) { return true; }, true) != nullptr;
		}

		// What workshop mode can build: furniture, walls, lights, containers, crops, turrets... A
		// message from another player is untrusted, so bases the workshop never places (explosions,
		// hazards, projectiles, unique NPCs) are refused: they would go off, or persist, in our save. Nor a power
		// armor frame (WorkshopApply::Shared): no copy of one, and ours stays where it is when a friend moves theirs.
		static_assert(ActorTemplates::SLOTS == Protocol::IDENTITY_TEMPLATES, "TESActorBaseData::templateForms, one per template use flag");

		// An actor form as ActorTemplates reads it: an NPC (its turret or robot keywords, its own or its race's, and its
		// templates), a leveled actor list (its entries), or anything else. None when no form is under the id.
		// The keyword the engine's own workshop code knows an armor rack by (+37DCD0, ID 2194898, reads it off this default
		// object): found by the object's name, which the engine files it under as it starts, so no address of ours. Null
		// without the add-on's data: nothing is a rack then, and the log says so once. Any thread, once the game's data is loaded.
		RE::BGSKeyword* RackKeyword()
		{
			static std::atomic<RE::BGSKeyword*> known{ nullptr };
			static std::atomic<bool>            said{ false };
			if (const auto keyword = known.load()) {
				return keyword;
			}
			const auto object = RE::TESForm::GetFormByEditorID<RE::BGSDefaultObject>(ArmorRacks::KEYWORD_OBJECT);
			const auto keyword = object ? object->GetForm<RE::BGSKeyword>() : nullptr;
			if (keyword) {
				known.store(keyword);
			}
			if (!said.exchange(true)) {
				REX::INFO("WorkshopSync: armor racks: {}", keyword ? std::format("known by the keyword {:08X}", keyword->GetFormID()) :
				                                            object  ? std::string{ "the game's data names no keyword for them: not shared" } :
				                                                      std::string{ "the game has no default object for them: not shared" });
			}
			return keyword;
		}

		ArmorRacks::Marks MarksOf(const RE::TESNPC& a_npc)
		{
			ArmorRacks::Marks marks{ .turret = a_npc.HasApplicableKeywordString("ActorTypeTurret"), .robot = a_npc.HasApplicableKeywordString("ActorTypeRobot") };
			if (const auto keyword = RackKeyword()) {
				const auto race = a_npc.GetFormRace();
				marks.rack = static_cast<const RE::BGSKeywordForm&>(a_npc).HasKeyword(keyword) || (race && static_cast<const RE::BGSKeywordForm*>(race)->HasKeyword(keyword));
			}
			return marks;
		}

		std::optional<ActorTemplates::Form> TemplateFormOf(std::uint32_t a_id, ArmorRacks::Asked a_asked)
		{
			const auto form = RE::TESForm::GetFormByID(a_id);
			if (!form) {
				return std::nullopt;
			}
			ActorTemplates::Form out;
			if (const auto npc = form->As<RE::TESNPC>()) {
				out.kind = ActorTemplates::Form::Kind::kNpc;
				out.builds = ArmorRacks::Says(MarksOf(*npc), a_asked);
				out.useFlags = npc->actorData.templateUseFlags.underlying();
				out.baseTemplate = npc->baseTemplateForm ? npc->baseTemplateForm->GetFormID() : 0;
				if (npc->templateForms) {
					for (std::size_t i = 0; i < ActorTemplates::SLOTS; ++i) {
						out.slots[i] = npc->templateForms[i] ? npc->templateForms[i]->GetFormID() : 0;
					}
				}
			} else if (const auto list = form->As<RE::TESLevCharacter>()) {
				out.kind = ActorTemplates::Form::Kind::kList;
				LeveledEntries::Each(list->leveledLists, list->baseListCount, [&](const auto& entry) {
					out.entries.push_back(entry.form ? entry.form->GetFormID() : 0);  // 0: judged unknown, so the list is no
				});
			}
			return out;
		}

		// Whether an actor base is a turret or a robot, its template chain followed (ActorTemplates::Builds).
		ActorTemplates::Verdict TurretChain(std::uint32_t a_base)
		{
			return ActorTemplates::Builds(a_base, [](std::uint32_t a_id) { return TemplateFormOf(a_id, ArmorRacks::Asked::kPieces); });
		}

		// Whether an actor base is a turret, robots left out: a turret is a piece of the settlement like any other, handed over,
		// moved, stored and scrapped as one. A robot can be a settler with a job or a companion, so it stays its builder's own.
		bool IsTurretBase(std::uint32_t a_base)
		{
			return ActorTemplates::Builds(a_base, [](std::uint32_t a_id) { return TemplateFormOf(a_id, ArmorRacks::Asked::kTurrets); }).builds;
		}

		// Whether a base is an armor rack's (ArmorRacks.h).
		bool IsRackBase(const RE::TESForm* a_base)
		{
			return a_base && a_base->Is(RE::ENUM_FORM_ID::kNPC_) && RackKeyword() &&
			       ActorTemplates::Builds(a_base->GetFormID(), [](std::uint32_t a_id) { return TemplateFormOf(a_id, ArmorRacks::Asked::kRacks); }).builds;
		}

		// ...and a reference our copy of a friend's one. Any thread (IsCopy).
		bool IsRackCopy(const RE::TESObjectREFR& a_ref) { return a_ref.As<RE::Actor>() && ArmorRacks::Shut(IsCopy(&a_ref), IsRackBase(a_ref.GetObjectReference())); }

		// An actor that is no turret: a settler, a companion, a robot, an armor rack. The base asked is the one it is reported under (a
		// templated turret's own base is made at runtime).
		bool NoTurretActor(const RE::TESObjectREFR& a_ref) { return a_ref.As<RE::Actor>() && !IsTurretBase(BaseIdOf(a_ref)); }

		// Why an NPC base is no piece workshop mode builds, for the "not placing" line: its race, its default template and the
		// traits template, and where the chain's verdict came from.
		std::string WhyNoTurret(const RE::TESBoundObject& a_base)
		{
			const auto npc = a_base.As<RE::TESNPC>();
			if (!npc) {
				return {};
			}
			const auto race = npc->GetFormRace();
			const auto traits = npc->templateForms ? npc->templateForms[ActorTemplates::TRAITS_SLOT] : nullptr;
			const auto chain = TurretChain(a_base.GetFormID());
			return std::format(" (race {:08X}, template {:08X}, traits template {:08X}, template flags {:04X}, unique={}: {} at {:08X})", race ? race->GetFormID() : 0,
				npc->baseTemplateForm ? npc->baseTemplateForm->GetFormID() : 0, traits ? traits->GetFormID() : 0, npc->actorData.templateUseFlags.underlying(), npc->IsUnique(),
				ActorTemplates::WhyName(chain.why), chain.decidedAt);
		}

		bool Buildable(const RE::TESBoundObject* a_base)
		{
			using T = RE::ENUM_FORM_ID;
			switch (a_base->GetFormType()) {
			case T::kSTAT:
			case T::kSCOL:
			case T::kMSTT:
			case T::kACTI:
			case T::kCONT:
			case T::kDOOR:
			case T::kLIGH:
			case T::kTERM:
			case T::kMISC:
			case T::kFLOR:
			case T::kTREE:
				return true;
			case T::kFURN:
				return WorkshopApply::Shared(true, Equipment::IsPowerArmorFrame(a_base));
			case T::kNPC_: {
				// Workshop mode builds turrets (and, with Automatron, robots); any other actor from a workshop
				// message is someone placing creatures or people on us. Those keywords are the race's (a
				// turret's own record has none), so the race's count too; a templated turret takes its race and keywords from
				// its template, followed by ActorTemplates (TurretChain).
				const auto npc = static_cast<const RE::TESNPC*>(a_base);
				return !npc->IsUnique() && a_base->GetFormID() != 0x00000007 && TurretChain(a_base->GetFormID()).builds;
			}
			default:
				return false;
			}
		}

		// A friend named something that is no workbench here as the workbench of their build or scrap: a
		// door, a vendor's chest, a building. Dropped, and the first of each said in the log.
		void RefuseAnchor(const Protocol::WorkshopItem& a_item, const RE::TESObjectREFR* a_anchor)
		{
			++anchorRefused;
			if (badAnchorsWarned.size() >= MAX_BAD_ANCHORS_WARNED) {
				badAnchorsWarned.clear();
			}
			if (badAnchorsWarned.insert(a_item.workshop).second) {
				const auto base = a_anchor ? a_anchor->GetObjectReference() : nullptr;
				REX::WARN("WorkshopSync: player {} named {:08X} (base {:08X}) as a workbench; it is none here, so their {} of {:08X} is dropped", a_item.playerId, a_item.workshop,
					base ? base->GetFormID() : 0, a_item.op == Protocol::WorkshopOp::kScrapped ? "scrap" : "build", a_item.refId);
			}
		}

		// Whether the piece stands within its workbench's reach (the bench is known to be loaded here).
		bool InReach(const Protocol::WorkshopItem& a_item)
		{
			const auto workshop = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.workshop);
			if (!workshop) {
				return false;
			}
			const RE::NiPoint3 at{ a_item.position[0], a_item.position[1], a_item.position[2] };
			return workshop->data.location.GetDistance(at) <= BUILD_REACH;
		}

		// Whether a container base holds things of its own (a bureau, a locker with loot): a new reference of it is made full.
		bool ComesStocked(const RE::TESBoundObject* a_base)
		{
			const auto container = a_base ? a_base->As<RE::TESObjectCONT>() : nullptr;
			return container && container->numContainerObjects != 0;
		}

		// A container just made of a base that comes stocked (ComesStocked) emptied here and now, as the workshop builds one:
		// its list made first (a reference never read has none, and the engine fills it from its base's container the first
		// time it is read, as an open does: the rig's container-contents check reads it so), then every stack taken out with
		// the engine's own RemoveItem (InventoryStacks), a quest's item left. Not the console's removeallitems: by all the rig
		// shows it empties the reference a moment after it is called (InventoryStacks.h), so what goes in right after it went
		// with it: the session's loot shown in a friend's copy as it is made (the book, BuiltHolders), or a friend's first put
		// at the host's piece of their build. A friend's toolbox copy held the host's 9 rounds and showed none as its menu
		// opened (the rig, 2026-11-28). How many stacks went. Main thread.
		std::uint32_t EmptyNow(RE::TESObjectREFR& a_ref)
		{
			MainThread::Assert("WorkshopSync::EmptyNow");
			const WorldSync::OwnContainerWork ourWork;  // what the base came with was never the machine's or the session's
			if (!a_ref.inventoryList) {
				std::uint32_t count = 0;
				a_ref.GetItemCount(count, RE::TESForm::GetFormByID(0x0000000F), false);  // any read makes the list
			}
			const auto emptied = InventoryStacks::RemoveAllBut(&a_ref, [](RE::TESBoundObject*, RE::ExtraDataList* a_extra) { return InventoryStacks::QuestItem(a_extra); });
			if (!a_ref.inventoryList) {
				REX::WARN("WorkshopSync: {:08X} still has no inventory list after a read: emptied with the engine's RemoveAllItems instead (its base's list made, then cleared)", a_ref.GetFormID());
				InventoryStacks::MoveAll(&a_ref);
			}
			return emptied;
		}

		void WatchRack(const Copy& a_copy);  // with the armor racks, below

		// Whether a copy of the piece may stand here (see WorkshopApply::Placeable).
		WorkshopApply::Placeable CanPlace(const Protocol::WorkshopItem& a_item)
		{
			const auto base = RE::TESForm::GetFormByID<RE::TESBoundObject>(a_item.base);
			const bool wire = IsWire(base) && a_item.wire;  // a wire is drawn from its shape: one without is nothing to draw
			if (base && Equipment::IsPowerArmorFrame(base)) {
				++unplaceable;
				return WorkshopApply::Placeable::kFrame;
			}
			if (!base || (!wire && !Buildable(base))) {
				++unplaceable;
				if (unplaceableBases.size() < 64 && unplaceableBases.insert(a_item.base).second) {
					REX::INFO("WorkshopSync: not placing player {}'s {:08X}: its base {:08X} is {}{}", a_item.playerId, a_item.refId, a_item.base,
						base ? base->GetFormTypeString() : "not in this game", base ? WhyNoTurret(*base) : std::string{});
				}
				return WorkshopApply::Placeable::kNo;
			}
			// A container the workshop builds starts empty; one whose base holds things of its own (a bureau) would
			// be loot, ours on opening the copy (and again on every rescue from it): its copy is emptied (Empty).
			if (ComesStocked(base)) {
				if (stockedBases.insert(base->GetFormID()).second) {
					REX::INFO("WorkshopSync: container {:08X} comes with things in it: its copies are emptied", base->GetFormID());
				}
				return WorkshopApply::Placeable::kStocked;
			}
			return WorkshopApply::Placeable::kYes;
		}

		// When a piece Create makes starts its scripts (OnInit, OnLoad, its power, activate and damage events).
		enum class Scripts
		{
			kByData,    // a copy of another game's piece: not started if its base carries only the bookkeeping script (CopyScripts)
			kAtFinish,  // the host's piece built for a friend: started once by the finish (FinishPiece), as the workshop starts one
		};

		// Whether a copy of a_base starts its scripts (BaseScriptRules::OnlyBookkeeping, read from the base's data). A copy is
		// another game's piece: the bookkeeping script on it would count it in our game's settlement too (its resources, a
		// settler's bed or job, its damage), where the game that built it already counts it. Any other script is the piece's
		// own working, and starts as before: a trap fires, a weapon rack takes a weapon (RackDisplays finds the rack), a door
		// or a gate opens, a mod's object works.
		bool CopyStartsScripts(const RE::TESBoundObject& a_base)
		{
			if (IsRackBase(&a_base)) {
				return false;  // its script opens the inventory at a press, blocked or not (ArmorRacks.h)
			}
			const auto names = BaseScripts::Of(&a_base);
			if (!names || !BaseScriptRules::OnlyBookkeeping(*names)) {
				return true;
			}
			if (inertBases.insert(a_base.GetFormID()).second) {
				REX::INFO("WorkshopSync: {:08X} carries only the settlement's bookkeeping script ({}): its copies start no scripts", a_base.GetFormID(),
					BaseScriptRules::BOOKKEEPING);
			}
			return false;
		}

		// An actor in the player's faction (rank 0), so it doesn't fire on us; nothing for any other piece.
		void ToPlayersSide(const RE::TESObjectREFR& a_ref)
		{
			if (a_ref.As<RE::Actor>()) {
				ConsoleQueue::Run(std::format("{:08X}.addtofaction {:08X} 0", a_ref.GetFormID(), SaveStrays::STAND_IN_FACTION));
			}
		}

		std::optional<Copy> Create(const Protocol::WorkshopItem& a_item, Scripts a_scripts = Scripts::kByData)
		{
			const auto cell = CellFor(a_item);
			const auto base = RE::TESForm::GetFormByID<RE::TESBoundObject>(a_item.base);
			if (!cell || !base) {
				return std::nullopt;
			}
			RE::NEW_REFR_DATA data;
			data.location = { a_item.position[0], a_item.position[1], a_item.position[2] };
			data.direction = { a_item.rotation[0], a_item.rotation[1], a_item.rotation[2] };
			data.object = base;
			data.interior = cell->IsInterior() ? cell : nullptr;
			data.world = cell->IsInterior() ? nullptr : cell->worldSpace;
			data.clearStillLoadingFlag = true;
			// CreateReferenceAtLocation (+2E5110) sends the script init (+5050C0, TESInitScriptEvent, which binds the scripts:
			// +10EB930) only when initializeScripts (+0x6C) is set (+2E59B9). The workshop's own build makes its piece with it
			// at 0 (+392540, ID 2195118) and starts the scripts once, at placement: MakeReferenceStatic (+38C3B0) calls +5050C0
			// for a new piece (+38C51B). The host's piece for a friend does the same (its finish's static step, under
			// NewItemScope), so it gets one start, not two. A copy starts them here, unless its base carries only the
			// bookkeeping script (CopyStartsScripts). What the engine starts on its own whatever this says: a leveled actor's
			// (+309B10, at +30A1D1).
			data.initializeScripts = a_scripts == Scripts::kByData && CopyStartsScripts(*base);
			const auto handle = EngineRefs::CreateReferenceAtLocation(data);
			const auto ref = handle.get();
			if (!ref) {
				return std::nullopt;
			}
			++(data.initializeScripts ? scriptsAtCreate : (a_scripts == Scripts::kAtFinish ? scriptsAtFinish : copiesWithoutScripts));
			if (const auto scale = RemoteEdits::ScaleToApply(a_item, 1.0f)) {
				ref->SetScale(*scale);
			}
			if (a_item.wire && IsWire(base)) {
				ShapeWire(*ref, *a_item.wire);
			}
			// A turret or robot the game builds is the settlement's, on the players' side, through its
			// workbench's scripts; a copy has none of that and would fire on us. It goes in the player's
			// faction (rank 0: rank 1 marks a stand-in, SaveStrays::StandInFaction). Not the host's own piece made for a friend:
			// its finish gives it to the workbench's scripts, as workshop mode does.
			if (a_scripts != Scripts::kAtFinish) {
				ToPlayersSide(*ref);
			}
			return MakeCopy(handle, Clock::now());
		}

		// Defined with the walk below.
		std::uint32_t          SpaceOf(const RE::TESObjectCELL* a_cell);
		bool                   HasScripts(RE::TESObjectREFR* a_ref);
		RemoteEdits::BuildArea BuildAreaState(const RE::TESObjectREFR& a_bench);
		// Defined with the shared workshop below.
		bool HostsReport(std::uint32_t a_player);
		bool WorldPieceEditApplies(const Protocol::WorkshopItem& a_item, RE::TESObjectREFR& a_bench, bool a_move);
		bool EngineCanStore(RE::TESObjectREFR& a_ref);
		bool Held(RE::TESObjectREFR& a_ref);
		bool InHand(std::uint32_t a_handle);  // the piece held, or the ghost of a new one
		void WireKeyAsk(RE::TESObjectREFR& a_copy, bool a_store);
		void AskScrap(RE::TESObjectREFR& a_copy);
		void AskStore(RE::TESObjectREFR& a_copy);
		void TakeOutHostsPiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench);
		void LinkToBench(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench);

		UnlinkedPiece::Link LinkOf(const RE::TESObjectREFR& a_ref, const RE::TESObjectREFR& a_bench)
		{
			const auto bench = BenchOf(a_ref);
			return !bench ? UnlinkedPiece::Link::kNone : bench == &a_bench ? UnlinkedPiece::Link::kThisBench : UnlinkedPiece::Link::kOtherBench;
		}

		// Whether the reference, as it stands here, is in the workbench's build area.
		RemoteEdits::Verdict AreaOf(const RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench)
		{
			const auto area = BuildAreaState(a_bench);
			const bool inArea = (area == RemoteEdits::BuildArea::kLoaded || area == RemoteEdits::BuildArea::kPartlyLoaded) &&
			                    RE::Workshop::IsLocationWithinBuildableArea(a_bench, a_ref.data.location);
			return RemoteEdits::ScrapReach(area, inArea, a_bench.data.location.GetDistance(a_ref.data.location));
		}

		// Whether a piece of the world is that workbench's here, or loose and may be taken in (UnlinkedPiece.h). a_base: what
		// the other game says it is (0: it names none).
		UnlinkedPiece::Judgement JudgePiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, std::uint32_t a_base)
		{
			const auto           base = a_ref.GetObjectReference();
			const auto           extra = a_ref.extraList.get();
			UnlinkedPiece::Facts facts;
			facts.link = LinkOf(a_ref, a_bench);
			facts.sameBase = base && (a_base == 0 || BaseIdOf(a_ref) == a_base);
			facts.piece = base && !a_ref.As<RE::Actor>() && Buildable(base);
			if (facts.link == UnlinkedPiece::Link::kNone && facts.sameBase && facts.piece) {
				facts.quest = extra && extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
				facts.switched = extra && extra->HasType(RE::EXTRA_DATA_TYPE::kEnableStateParent);
				facts.sameSpace = SpaceOf(a_bench.GetParentCell()) != 0 && SpaceOf(a_bench.GetParentCell()) == SpaceOf(a_ref.GetParentCell());
				facts.canScrap = CanScrap(a_ref);
				facts.area = AreaOf(a_ref, a_bench);
			}
			return UnlinkedPiece::Judge(facts);
		}

		// A piece of the world itself (the junk a settlement starts with) that its player scrapped: it goes
		// from our world too. False until it's loaded here (or, while its workbench's build-area volumes
		// aren't, until they are). Only what workshop mode could have scrapped: named with a real workbench,
		// in that workbench's cell or worldspace and inside its build area, the same object (base) as theirs,
		// something the game lets a player scrap, and nothing alive, a quest's, switched by an enable parent
		// or with a script on it (the same pieces the host's own walk leaves alone, WhyNotScrapped). What our
		// copy holds goes to our copy of the workbench first, as the game's own scrap does: their scrap gave
		// them its contents, ours would have vanished with it (a dresser we keep our stash in).
		//
		// Under the shared-workshop rule the host's world decides for its settlements' own pieces (a pre-placed crop, bed or
		// pump, linked to the workbench): what the host's game scrapped or stored of them is taken out here in full, script
		// or no script (SharedWorkshop::OnWorldScrapped, TakeOutHostsPiece), never while our player holds it in workshop mode.
		bool TryScrapWorldRef(const Protocol::WorkshopItem& a_item)
		{
			if (!CellFor(a_item)) {
				return false;
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.refId);
			if (!ref) {
				return false;  // its cell isn't loaded yet
			}
			if (ref->IsDisabled() || ref->IsDeleted()) {
				return true;
			}
			const auto workshop = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.workshop);
			if (!IsWorkbenchAnchor(workshop)) {
				RefuseAnchor(a_item, workshop);
				return true;
			}
			const auto base = ref->GetObjectReference();
			const auto extra = ref->extraList.get();
			const bool quest = extra && extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
			const bool switched = extra && extra->HasType(RE::EXTRA_DATA_TYPE::kEnableStateParent);
			// Why it is left standing here, said for the first few (a pre-placed crop the host stored stayed in the friend's
			// game for a week before anyone knew which test refused it).
			const char* why = nullptr;
			bool        takeOut = false;
			if (!base || base->GetFormID() != a_item.base) {
				why = "not the same object here";
			} else if (ref->As<RE::Actor>() || !Buildable(base)) {
				why = "not a piece workshop mode builds or scraps";
			} else if (quest) {
				why = "a quest holds it";
			} else if (switched) {
				why = "an enable parent switches it";
			} else if (SpaceOf(workshop->GetParentCell()) != SpaceOf(ref->GetParentCell())) {
				why = "not in its workbench's cell or worldspace";
			} else if (!WorldPieceEditApplies(a_item, *workshop, false)) {
				why = "our player owns this settlement, and the one who scrapped it was not at it";
			} else {
				// The host's game's report of a piece linked here to the very workbench it names: its settlement's own piece.
				const auto link = LinkOf(*ref, *workshop);
				const bool hostsReport = HostsReport(a_item.playerId);
				const bool hostsPiece = hostsReport && link == UnlinkedPiece::Link::kThisBench;
				switch (SharedWorkshop::OnWorldScrapped(hostsReport, link, CanScrap(*ref), hostsPiece && EngineCanStore(*ref), HasScripts(ref))) {
				case SharedWorkshop::WorldScrapped::kNotScrappable:
					why = "the game doesn't let a player scrap it";
					break;
				case SharedWorkshop::WorldScrapped::kScripted:
					why = "a script is on it (a crop, a bed: this game's workshop scripts count it, and would not be told), and it is not the host's settlement's own piece";
					break;
				case SharedWorkshop::WorldScrapped::kTakeOut:
					takeOut = true;
					break;
				case SharedWorkshop::WorldScrapped::kSwitchOff:
					break;
				}
			}
			if (why) {
				++scrapRefused;
				static std::uint32_t logged = 0;
				if (logged++ < 16) {
					REX::INFO("WorkshopSync: a friend's scrap (or store) of {:08X} (base {:08X}) is not applied here: {}", a_item.refId, a_item.base, why);
				}
				return true;
			}
			switch (AreaOf(*ref, *workshop)) {
			case RemoteEdits::Verdict::kWait:
				scrapsDeferred.insert(a_item.refId);
				return false;
			case RemoteEdits::Verdict::kRefuse:
				++scrapRefused;
				return true;
			default:
				break;
			}
			if (Held(*ref)) {
				// In our player's hands in workshop mode: the engine's drop would link it to the workbench and count it again, a
				// loose piece too. Once it is put down (RetryPutDown).
				scrapsDeferred.insert(a_item.refId);
				scrapsHeld.Note(a_item.refId);
				return false;
			}
			Gifts::ContainerGoing(ref->GetFormID());  // our copies of the gifts in it leave it first: none goes to the workbench
			if (HoldsItems(ref)) {
				InventoryStacks::MoveAll(ref, workshop);  // as ScrapReference gives the workbench a piece's contents, now
				REX::INFO("WorkshopSync: a friend scrapped {:08X}; what it held here went to workbench {:08X}", ref->GetFormID(), workshop->GetFormID());
			}
			if (takeOut) {
				TakeOutHostsPiece(*ref, *workshop);
			} else {
				ref->Disable();
			}
			++worldScrapped;
			return true;
		}

		bool ScrapWorldRef(const Protocol::WorkshopItem& a_item)
		{
			if (!TryScrapWorldRef(a_item)) {
				return false;
			}
			scrapsDeferred.erase(a_item.refId);
			return true;
		}

		// The game, as WorkshopApply sees it.
		struct EngineWorld
		{
			using Copy = WorkshopSync::Copy;

			// Its settlement is here, and the cell it stands in attached (SpotAttached): what waits for it is tried again then.
			bool Loaded(const Protocol::WorkshopItem& a_item)
			{
				const auto cell = CellFor(a_item);
				return cell && (cell->IsInterior() || SpotAttached(a_item));
			}
			void Refused(const Protocol::WorkshopItem& a_item, PieceRefusals::Why a_why)
			{
				SayRefused(std::format("player {}'s", a_item.playerId), a_item.refId, a_item.base, a_item.workshop, a_why, "not placed here");
			}
			WorkshopCells::Where     WhereOf(const Protocol::WorkshopItem& a_item) { return WorkshopSync::WhereOf(a_item); }
			WorkshopCells::Where     WhereScrapped(const Protocol::WorkshopItem& a_item) { return WorkshopSync::WhereScrapped(a_item); }
			// Named with a real workbench (else dropped, said once in the log), and within its reach.
			bool InReach(const Protocol::WorkshopItem& a_item)
			{
				if (const auto anchor = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.workshop); !IsWorkbenchAnchor(anchor)) {
					RefuseAnchor(a_item, anchor);
					return false;
				}
				return WorkshopSync::InReach(a_item);
			}
			auto                     StandingOf(const Copy& a_copy) { return WorkshopSync::StandingOf(a_copy); }
			auto                     Refind(const Copy& a_copy) { return WorkshopSync::StandingOf(a_copy, true); }
			void                     MoveTo(const Copy& a_copy, const Protocol::WorkshopItem& a_item) { WorkshopSync::MoveTo(a_copy, a_item); }
			void                     MoveAcross(const Copy& a_copy, const Protocol::WorkshopItem& a_item) { WorkshopSync::MoveAcross(a_copy, a_item); }
			// A copy made, or found standing from an earlier session: ours to remove, and out of workshop mode's reach. Noted with
			// the workbench its report names, which a crafting station's copy reads as its settlement (CraftingWorkshop.h).
			void Keep(const Copy& a_copy, const Protocol::WorkshopItem& a_item)
			{
				NoteCopy(a_copy, a_item.workshop, a_item.playerId);
				WatchRack(a_copy);
				if (const auto ref = Live(a_copy)) {
					BlockInteraction(*ref);
				}
			}
			WorkshopApply::Placeable CanPlace(const Protocol::WorkshopItem& a_item) { return WorkshopSync::CanPlace(a_item); }
			std::optional<Copy>      Create(const Protocol::WorkshopItem& a_item)
			{
				auto made = WorkshopSync::Create(a_item);
				if (made) {
					Trace::Mark(Trace::MarkId::kWsCopy, made->id, a_item.refId);
				}
				return made;
			}
			// Destroys what the copy holds (its base's things: it was just made), as the workshop's own build does: there and
			// then (EmptyNow), before the book's share of the piece goes in.
			void Empty(const Copy& a_copy)
			{
				if (const auto ref = Live(a_copy)) {
					EmptyNow(*ref);
				}
			}
			bool                     ScrapWorldRef(const Protocol::WorkshopItem& a_item) { return WorkshopSync::ScrapWorldRef(a_item); }

			void Discard(const Copy& a_copy)
			{
				Trace::Mark(Trace::MarkId::kWsCopyGone, a_copy.id);
				ForgetCopy(a_copy);
				auto copy = a_copy;
				Remove(copy, "discarded: scrapped, moved, made again or the session ended");
			}

			// The same, but what our player kept in it goes into a_heir, the copy kept of the same piece (WorkshopApply::Place):
			// now, or when the graveyard deletes it (Copy::heir, looked up again then).
			void DiscardInto(const Copy& a_copy, const Copy& a_heir)
			{
				Trace::Mark(Trace::MarkId::kWsCopyGone, a_copy.id, a_heir.id);
				ForgetCopy(a_copy);
				auto copy = a_copy;
				copy.heir = a_heir.id;
				Remove(copy, "made again, or a leftover beside the copy kept");
			}

			bool OwnLoaded(const Protocol::WorkshopItem& a_item) { return SaveGuard::LookUp<RE::TESObjectREFR>(a_item.refId) != nullptr; }

			// Whether it is loose here, at a workbench whose build area isn't loaded far enough to say if it may be taken in.
			bool OwnWaits(const Protocol::WorkshopItem& a_item)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.refId);
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.workshop);
				return ref && !ref->IsDisabled() && !ref->IsDeleted() && IsWorkbenchAnchor(bench) && JudgePiece(*ref, *bench, a_item.base).take == UnlinkedPiece::Take::kWait;
			}

			// Ours of a piece of the world a friend moved, if a friend may move it: the same object, standing, one of that
			// workbench's own workshop items here too or a loose one that may become it (JudgePiece), and at a settlement whose
			// pieces that player may arrange here (WorldPieceEditApplies, which says its own refusals).
			std::optional<Copy> OwnPiece(const Protocol::WorkshopItem& a_item)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.refId);
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.workshop);
				const char* why = nullptr;
				if (!ref || ref->IsDisabled() || ref->IsDeleted()) {
					why = "it is gone here";
				} else if (!IsWorkbenchAnchor(bench)) {
					why = "no workbench under the id it names";
				} else if (const auto judged = JudgePiece(*ref, *bench, a_item.base); judged.take != UnlinkedPiece::Take::kLinked && judged.take != UnlinkedPiece::Take::kTakeIn) {
					why = judged.why ? judged.why : "its workbench's build area isn't loaded";
				}
				if (why) {
					static std::uint32_t logged = 0;
					if (logged++ < 16) {
						REX::INFO("WorkshopSync: player {}'s move of {:08X} (base {:08X}) at workbench {:08X} is not made here: {}", a_item.playerId, a_item.refId, a_item.base,
							a_item.workshop, why);
					}
					return std::nullopt;
				}
				if (!WorldPieceEditApplies(a_item, *bench, true)) {
					return std::nullopt;
				}
				return MakeCopy(ref->GetHandle(), Clock::now());
			}

			// A loose one OwnPiece let through: linked to the workbench, as the engine's drop did in the mover's game.
			bool LinkOwn(const Copy& a_copy, const Protocol::WorkshopItem& a_item)
			{
				const auto ref = Live(a_copy);
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.workshop);
				if (!ref || !bench || BenchOf(*ref)) {
					return false;
				}
				LinkToBench(*ref, *bench);
				return true;
			}

			std::optional<Copy> FindExisting(const Protocol::WorkshopItem& a_item)
			{
				const auto existing = WorkshopSync::FindExisting(a_item);
				return existing ? std::optional<Copy>{ MakeCopy(existing->GetHandle(), Clock::now()) } : std::nullopt;
			}

			// Keep gave it the keyword (since 0.9.0); nothing else of ours, nor the game, gives a frame that one. Not a
			// frame that holds anything: Delete hands back only a container's, and a player may have fitted that one out
			// (or it is their own suit an earlier session took over), so it stays, pieces and all.
			bool MadeByUs(const Copy& a_copy)
			{
				const auto ref = Live(a_copy);
				return ref && Blocked(*ref) && !HoldsItems(ref.get());
			}

			// What FindExisting may take over or replace: it carries the keyword our copies carry (Keep gives it, saves keep it) and
			// is no workshop object of the player's own. A copy that holds items qualifies (its contents are rescued as it goes).
			bool CarriesKeyword(const Copy& a_copy)
			{
				const auto ref = Live(a_copy);
				return ref && Blocked(*ref) && !IsWorkshopObject(ref.get());
			}

			bool OursAt(const Protocol::WorkshopItem& a_item) { return WorkshopSync::OursAt(a_item); }
			bool CopyAt(const Protocol::WorkshopItem& a_item) { return WorkshopSync::CopyAt(a_item); }

			// Only a copy of ours (it has the keyword Keep gives): never a loose thing of the same object.
			std::optional<Copy> LeftoverAt(const Protocol::WorkshopItem& a_item)
			{
				const auto leftover = AtSpot(a_item, [](RE::TESObjectREFR* a_ref) { return !IsWorkshopObject(a_ref) && Blocked(*a_ref); });
				return leftover ? std::optional<Copy>{ MakeCopy(leftover->GetHandle(), Clock::now()) } : std::nullopt;
			}
		};

		// Tries again what waits in, or next to, a cell that just attached (in line with the rest: a cell
		// can bring up hundreds).
		void TryPendingNear(const WorkshopCells::Where& a_cell)
		{
			inbox.Retry(inbox.Pending().Near(a_cell));
		}

		// Tries again the scraps that wait for one of the references of a cell that just attached,
		// whatever cell they were filed under. A scrap tells where its player's piece stood when they
		// scrapped it: if they had moved it first, maybe cells from where ours stands, and a reference
		// that isn't persistent can't be looked up, to find where ours stands, until its cell loads.
		void TryPendingScrapsIn(std::uint32_t a_cell)
		{
			if (!inbox.Pending().WaitsForRefs()) {
				return;
			}
			const auto cell = RE::TESForm::GetFormByID<RE::TESObjectCELL>(a_cell);
			if (!cell || !cell->IsAttached()) {
				return;
			}
			std::vector<Key> keys;
			{
				const RE::BSAutoLock l{ cell->spinLock };
				for (const auto& ref : cell->references) {
					if (ref && Protocol::IsShareableRef(ref->GetFormID())) {
						const auto waiting = inbox.Pending().For(ref->GetFormID());
						keys.insert(keys.end(), waiting.begin(), waiting.end());
					}
				}
			}
			inbox.Retry(keys);
		}

		// ---- Cells as they attach -----------------------------------------------------------------

		constexpr auto CELL_LOOK_INTERVAL = std::chrono::seconds(1);
		// A cell that left between two looks at a piece is noticed before the second, which is dropped then (Compare::Drop).
		static_assert(CELL_LOOK_INTERVAL <= BenchCompare::LOOK_AGAIN);

		struct AttachedCell
		{
			std::uint32_t        id;
			WorkshopCells::Where where;
		};

		std::set<std::uint32_t> attachedCells;  // the cells attached at the last look
		Clock::time_point       nextCellLook{};

		// The cells attached since the last look (after a game load, all of them), and (a_all) every cell attached now.
		std::vector<AttachedCell> NewlyAttachedCells(std::vector<WorkshopCells::Where>* a_all = nullptr)
		{
			std::vector<AttachedCell> fresh;
			const auto                tes = RE::TES::GetSingleton();
			if (!tes) {
				return fresh;
			}
			std::set<std::uint32_t> attached;
			const auto note = [&](RE::TESObjectCELL* a_cell) {
				const auto           id = a_cell->GetFormID();
				WorkshopCells::Where where;
				if (a_cell->IsInterior()) {
					where = WorkshopCells::Interior(id);
				} else if (const auto exterior = a_cell->cellData.exterior; exterior && a_cell->worldSpace) {
					where = { a_cell->worldSpace->GetFormID(), exterior->cellX, exterior->cellY };
				}
				if (a_all && where.space != 0) {
					a_all->push_back(where);
				}
				attached.insert(id);
				if (!attachedCells.contains(id)) {
					fresh.push_back({ id, where });
				}
			};
			if (tes->interiorCell) {
				note(tes->interiorCell);
			} else if (const auto grid = tes->gridCells) {
				for (std::uint32_t x = 0; x < grid->dimension; ++x) {
					for (std::uint32_t y = 0; y < grid->dimension; ++y) {
						const auto gridCell = grid->Get(x, y);
						const auto cell = gridCell ? gridCell->cell : nullptr;
						if (cell && cell->IsAttached()) {
							note(cell);
						}
					}
				}
			}
			attachedCells = std::move(attached);
			return fresh;
		}

		bool CellLooked(std::uint32_t a_cell)
		{
			return attachedCells.contains(a_cell);
		}

		// ---- Settlement junk the host scrapped before the session ------------------------------------
		//
		// The walk, and what it reports once, is SavedScraps::Walk (see there); the game behind it is
		// here: what a reference is to the walk, where a workbench's build area reaches, and the report.
		// Switched off alone isn't scrapped: the game starts plenty of references off (quest props, things
		// an enable marker turns on), and junk a friend scrapped is only switched off here. Nor is
		// everything deleted: quests and scripts delete things too, and what a friend's game takes away
		// stays away from their save for good, so only what the game itself would let a player scrap,
		// inside a workbench's build area, counts (see WhyNotScrapped).
		//
		// The save has no list of the pieces scrapped. The workbench's workshop data has a deletedItems
		// list, but that holds base objects with counts: the workshop's stored items (Workshop::DestroyItem
		// adds the base of a piece stored in workshop mode, Workshop::AddStoredItem adds to it, and
		// building from the store takes one back through UseDeletedItem). It names no reference.

		// The interior cell, or the worldspace: workbench and junk must share it.
		std::uint32_t SpaceOf(const RE::TESObjectCELL* a_cell)
		{
			if (!a_cell) {
				return 0;
			}
			if (a_cell->IsInterior()) {
				return a_cell->GetFormID();
			}
			return a_cell->worldSpace ? a_cell->worldSpace->GetFormID() : 0;
		}

		// A settlement's workbench: it holds the workshop's own data (power grids and the like).
		bool IsBench(RE::TESObjectREFR* a_ref)
		{
			return !a_ref->IsDisabled() && !a_ref->As<RE::Actor>() && a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kWorkshop);
		}

		// Whether a script is attached to the reference (from its base, or of its own): a quest's or a
		// trigger's object, or a settlement object a script keeps count of. A plain ObjectReference
		// object is only Papyrus holding the reference somewhere (an event about it), not a script on it.
		bool HasScripts(RE::TESObjectREFR* a_ref)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm) {
				return false;
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), a_ref);
			if (handle == handles.EmptyHandle()) {
				return false;
			}
			bool                                                                                      scripted = false;
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				const auto type = a_object ? a_object->type.get() : nullptr;
				if (type && _stricmp(type->GetName(), "ObjectReference") != 0) {
					scripted = true;
					return Papyrus::BOUND_DONE;
				}
				return Papyrus::BOUND_NEXT;  // past a plain ObjectReference object to the scripts after it
			} };
			vm->ForEachBoundObject(handle, visit);
			return scripted;
		}

		// Why the reference isn't junk scrapped in workshop mode, or nullptr if it is. Scrapping switches a
		// piece of the world off and marks it deleted; the game must let a player scrap it, and a
		// friend's game take it away (see ScrapWorldRef). What a quest or a script deleted isn't: a
		// reference a quest holds, one an enable parent switches, one with a script attached. Nor loose
		// items: taken or scrapped, we can't tell which, and what players pick up isn't the workshop's
		// business.
		const char* WhyNotScrapped(RE::TESObjectREFR* a_ref)
		{
			if (!a_ref->IsDisabled() || !a_ref->IsDeleted()) {
				return "not switched off and deleted";
			}
			const auto base = a_ref->GetObjectReference();
			if (!base || (base->GetFormID() >> 24) == 0xFF || a_ref->As<RE::Actor>() || base->Is(RE::ENUM_FORM_ID::kMISC) || !Buildable(base)) {
				return "not a piece workshop mode builds or scraps";
			}
			const auto extra = a_ref->extraList.get();
			if (extra && extra->HasType(RE::EXTRA_DATA_TYPE::kEnableStateParent)) {
				return "an enable parent switches it";
			}
			if (extra && extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray)) {
				return "a quest holds it";
			}
			if (!CanScrap(*a_ref)) {
				return "the game doesn't let a player scrap it";
			}
			if (HasScripts(a_ref)) {
				return "a script is attached to it";
			}
			return nullptr;
		}

		// What links a build-area volume (a primitive) to its workbench: the form of the default object
		// WorkshopLinkedPrimitiveKeyword, as Workshop::IsLocationWithinBuildableArea reads it.
		constexpr REL::ID BUILD_AREA_KEYWORD{ 0, 0, 4797312 };
		// How far a build area reaches from its workbench while none of its volumes is loaded.
		constexpr float   BUILD_AREA_RADIUS = RemoteEdits::BUILD_AREA_RADIUS;

		// Whether build-area volumes are linked to the workbench, and how many of them are loaded. The game's
		// own test then decides by the loaded ones alone. While none is, it falls back to a radius, but around the
		// settlement the player is at in workshop mode (its location's marker and radius) whichever workbench
		// it is asked about, and around the workbench only outside workshop mode.
		RemoteEdits::BuildArea BuildAreaState(const RE::TESObjectREFR& a_bench)
		{
			static Runtime::Relocation<RE::BGSKeyword**> keyword{ BUILD_AREA_KEYWORD };
			const auto children = a_bench.extraList ? a_bench.extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
			if (!children || !*keyword) {
				return RemoteEdits::BuildArea::kNoVolumes;
			}
			std::size_t linked = 0, loaded = 0;
			for (const auto& child : children->linkedChildren) {
				if (child.keyword != *keyword) {
					continue;
				}
				++linked;
				const auto volume = child.REFR.get();
				loaded += volume && volume->extraList && volume->extraList->GetPrimitive();
			}
			if (linked == 0) {
				return RemoteEdits::BuildArea::kNoVolumes;
			}
			return loaded == 0 ? RemoteEdits::BuildArea::kNotLoaded : (loaded < linked ? RemoteEdits::BuildArea::kPartlyLoaded : RemoteEdits::BuildArea::kLoaded);
		}

		bool BuildAreaLoaded(const RE::TESObjectREFR& a_bench)
		{
			const auto area = BuildAreaState(a_bench);
			return area == RemoteEdits::BuildArea::kLoaded || area == RemoteEdits::BuildArea::kPartlyLoaded;
		}

		// Whether the spot is in the workbench's build area: inside one of the build-area volumes linked
		// to it (the game's own test, Workshop::IsLocationWithinBuildableArea), or, while none of them is
		// loaded, within BUILD_AREA_RADIUS of it (the game's fallback outside workshop mode, measured here
		// so the settlement the player is building at doesn't stand in for every workbench).
		bool InBuildArea(const RE::TESObjectREFR& a_bench, const RE::NiPoint3& a_at)
		{
			if (BuildAreaLoaded(a_bench)) {
				return RE::Workshop::IsLocationWithinBuildableArea(a_bench, a_at);
			}
			return a_bench.data.location.GetDistance(a_at) <= BUILD_AREA_RADIUS;
		}

		// The cell to walk, if it's attached: for a worldspace's persistent references, its persistent
		// cell, while we're in that worldspace.
		RE::TESObjectCELL* CellOf(const SavedScraps::Cell& a_cell)
		{
			if (a_cell.persistent) {
				const auto tes = RE::TES::GetSingleton();
				const auto world = tes ? tes->worldSpace : nullptr;
				return world && world->GetFormID() == a_cell.id ? world->persistentCell : nullptr;
			}
			const auto cell = RE::TESForm::GetFormByID<RE::TESObjectCELL>(a_cell.id);
			return cell && cell->IsAttached() ? cell : nullptr;  // it may have gone since the look
		}

		bool ClearableKind(RE::TESObjectREFR& a_ref)
		{
			const auto base = a_ref.GetObjectReference();  // (as WhyNotScrapped asks it of one that is gone)
			return base && (base->GetFormID() >> 24) != 0xFF && !base->Is(RE::ENUM_FORM_ID::kMISC) && Buildable(base) && CanScrap(a_ref);
		}

		bool InBenchArea(const RE::TESObjectREFR& a_bench, const RE::TESObjectREFR& a_ref)
		{
			return SpaceOf(a_bench.GetParentCell()) != 0 && SpaceOf(a_bench.GetParentCell()) == SpaceOf(a_ref.GetParentCell()) &&
			       a_bench.data.location.GetDistance(a_ref.data.location) <= BUILD_REACH && InBuildArea(a_bench, a_ref.data.location);
		}

		// What WorkshopCleared asks of the workshop.
		WorkshopCleared::Workshop ClearedWorkshop()
		{
			return { .us = ourId,
				.runnerOf = &RunnerOf,
				.isWorkbench = [](RE::TESObjectREFR& a_ref) { return IsWorkbenchAnchor(&a_ref); },
				.scrappable = &ClearableKind,
				.scripted = [](RE::TESObjectREFR& a_ref) { return HasScripts(&a_ref); },
				.holdsItems = [](RE::TESObjectREFR& a_ref) { return HoldsItems(&a_ref); },
				.inArea = &InBenchArea };
		}

		// The game, as SavedScraps::Walk asks it.
		struct WalkEngine
		{
			bool host = false;  // the host's game walks

			// The cell's references (their IDs), taken under its lock: the cell's own list changes as
			// references come and go. Not ones made at runtime: ours, a copy, something dropped.
			std::optional<SavedScraps::Snapshot> Refs(const SavedScraps::Cell& a_cell)
			{
				const auto cell = CellOf(a_cell);
				if (!cell) {
					return std::nullopt;
				}
				SavedScraps::Snapshot snapshot{ a_cell.persistent ? a_cell.id : SpaceOf(cell), {} };
				const RE::BSAutoLock  l{ cell->spinLock };
				snapshot.refs.reserve(cell->references.size());
				for (const auto& ref : cell->references) {
					if (ref && Protocol::IsShareableRef(ref->GetFormID())) {
						snapshot.refs.push_back(ref->GetFormID());
					}
				}
				return snapshot;
			}

			bool Attached(const SavedScraps::Cell& a_cell) { return CellOf(a_cell) != nullptr; }

			// What the reference is to the walk. Only workbenches are looked for among a worldspace's
			// persistent references (a_benchesOnly): no more is asked of one switched off there.
			std::optional<SavedScraps::Seen> Examine(std::uint32_t a_id, bool a_benchesOnly)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!ref) {
					return std::nullopt;
				}
				if (!ref->IsDisabled()) {
					if (!a_benchesOnly) {
						WorkshopCleared::SawStanding(ClearedWorkshop(), a_id);
					}
					return IsBench(ref.get()) ? SavedScraps::Seen::kBench : SavedScraps::Seen::kStanding;
				}
				if (a_benchesOnly || !ref->IsDeleted()) {
					return SavedScraps::Seen::kOff;
				}
				return WhyNotScrapped(ref.get()) ? SavedScraps::Seen::kDeleted : SavedScraps::Seen::kScrapped;
			}

			bool Loaded(std::uint32_t a_id) { return SaveGuard::LookUp<RE::TESObjectREFR>(a_id) != nullptr; }

			// Whether the piece stands in the workbench's build area: within its reach (the largest in the
			// game, before the game's own test), and inside it (see WorkshopSync::InBuildArea).
			bool InBuildArea(std::uint32_t a_bench, std::uint32_t a_ref)
			{
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
				return bench && ref && bench->data.location.GetDistance(ref->data.location) <= BUILD_REACH && WorkshopSync::InBuildArea(*bench, ref->data.location);
			}

			// Reports the piece scrapped at its workbench, as a scrap made in the session is; false if either
			// is gone, or the report isn't taken.
			bool Report(std::uint32_t a_ref, std::uint32_t a_bench)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
				if (!ref || !bench) {
					return false;
				}
				// What the host had scrapped before the session goes from every world. At a settlement a friend's game runs, what
				// that friend had scrapped is only hidden from the others, and told by that game (false: not in the ledger, so the next
				// walk finds it again, should the settlement's runner change).
				if (const auto runner = RunnerOf(a_bench); runner != 0 || !host) {
					if (runner != 0 && runner == ourId) {
						WorkshopCleared::SawScrapped(a_bench, a_ref);
					}
					return false;
				}
				return ReportRef(ref, bench, Protocol::WorkshopOp::kScrapped);
			}
		};

		SavedScraps::Walk<WalkEngine> walk{ sentScraps };
		Clock::time_point             lastSend{};  // when the walk's reports last had their turn

		// ---- What the host (and, by the host's rule, a guest) built before the session -----------------
		//
		// See BuiltWalk. The pieces are found in each cell as it attaches (and the worldspace's persistent
		// cell), and in the list of workshop items of each workbench found there (which names pieces in cells
		// that aren't loaded, while they are in memory).

		BuiltWalk::Walk       builtWalk;
		BenchCompare::Compare compare;  // what a script builds (below). The main thread
		std::uint32_t         builtWorld = 0;  // the worldspace whose persistent cell was looked over

		BuiltWalk::Piece PieceOf(RE::TESObjectREFR& a_ref)
		{
			// The object it is reported under (BaseIdOf): a templated turret's own base is one the engine made at run time, and
			// names the turret workshop mode built.
			const auto baseId = BaseIdOf(a_ref);
			const auto base = baseId != 0 ? RE::TESForm::GetFormByID<RE::TESBoundObject>(baseId) : nullptr;
			const auto bench = BenchOf(a_ref);
			return { .ref = a_ref.GetFormID(),
				.bench = bench && IsWorkbenchAnchor(bench) ? bench->GetFormID() : 0,
				.buildable = base && (Buildable(base) || IsWire(base)),
				.copy = IsCopy(&a_ref),
				.off = a_ref.IsDisabled() || a_ref.IsDeleted() };
		}

		void OfferBuilt(std::uint32_t a_id)
		{
			if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) }) {
				const auto piece = PieceOf(*ref);
				if (!SharesBuiltAt(piece.bench)) {
					return;  // our own piece at a settlement another player's game runs stays out of the session (bShareGuestBuilds or not): put away
				}
				builtWalk.Offer(piece);
			}
		}

		// The workshop items the workbench lists.
		void OfferBenchItems(std::uint32_t a_bench)
		{
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
			const auto children = bench && bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
			if (!children) {
				return;
			}
			std::vector<std::uint32_t> ids;
			for (const auto& child : children->linkedChildren) {
				if (child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD) {
					if (const auto ref = child.REFR.get(); ref && !Protocol::IsShareableRef(ref->GetFormID())) {
						ids.push_back(ref->GetFormID());
					}
				}
			}
			for (const auto id : ids) {
				OfferBuilt(id);
			}
		}

		// The cell's pieces made at runtime, and its workbenches' lists (taken under the cell's lock, looked at
		// after).
		void OfferBuiltIn(RE::TESObjectCELL* a_cell)
		{
			if (!a_cell) {
				return;
			}
			std::vector<std::uint32_t> made, benches;
			{
				const RE::BSAutoLock l{ a_cell->spinLock };
				for (const auto& ref : a_cell->references) {
					if (!ref) {
						continue;
					}
					const auto id = ref->GetFormID();
					if ((id >> 24) == 0xFF) {
						made.push_back(id);
					} else if (ref->extraList && ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kWorkshop)) {
						benches.push_back(id);
					}
				}
			}
			for (const auto id : made) {
				OfferBuilt(id);
			}
			for (const auto id : benches) {
				OfferBenchItems(id);
			}
		}

		struct BuiltEngine
		{
			// Waits while the send queue is half full: the session's own building goes first.
			bool Report(const BuiltWalk::Piece& a_piece)
			{
				{
					std::scoped_lock l{ outLock };
					if (outgoing.Size() >= SendPacer::WORKSHOP_QUEUED / 2) {
						return false;
					}
				}
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_piece.ref) };
				const auto                             bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_piece.bench);
				if (a_piece.late && compare.Knows(a_piece.ref)) {
					return true;  // reported since it was put in line (the workshop's own event)
				}
				// (Whose settlement it is may have changed while the piece was in line.)
				if (ref && bench && !ref->IsDisabled() && !ref->IsDeleted() && SharesBuiltAt(a_piece.bench)) {
					if (!a_piece.late) {
						compare.Walked(a_piece.ref, ref->GetHandle().get_handle());
					}
					if (ReportRef(ref.get(), bench, Protocol::WorkshopOp::kPlaced) && a_piece.late) {
						SettleLater(ref.get(), bench);  // the script that placed it may move it yet
					}
				}
				return true;  // gone since: nothing to report
			}
		};

		void OfferAndReportBuilt(const std::vector<std::uint32_t>& a_cells)
		{
			const auto tes = RE::TES::GetSingleton();
			const auto world = tes && !tes->interiorCell ? tes->worldSpace : nullptr;
			if (world && world->persistentCell && world->GetFormID() != builtWorld) {
				builtWorld = world->GetFormID();
				OfferBuiltIn(world->persistentCell);
			}
			for (const auto cell : a_cells) {
				const auto found = RE::TESForm::GetFormByID<RE::TESObjectCELL>(cell);
				if (found && found->IsAttached()) {
					OfferBuiltIn(found);
				}
			}
		}

		// ---- Which of the pieces the session keeps as ours our world lacks (WorkshopAudit) ----------------------------

		// The world is settled enough to say what it lacks: the player in a cell, no loading screen or load under way, no
		// menu stopping the game, not the opening (a new game's world isn't the session's yet). As the session ends
		// (OnWorldGone, Reset) the list is gone already.
		bool AuditSettled()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && player->GetParentCell() && !Hud::LoadingScreenUp() && Hud::IsSettled() && !GameStop::Now() && !Story::InOpening();
		}

		// Under auditLock (cellAges, auditClock).
		struct AuditEngine
		{
			WorkshopAudit::Seen Look(const Protocol::WorkshopItem& a_item)
			{
				using WorkshopAudit::Seen;
				using Keep = BenchCompare::Compare::Keep;
				if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_item.refId) }) {
					if (!ref->IsDeleted() && compare.Keeps(a_item.refId, ref->GetHandle().get_handle()) == Keep::kStands) {
						return Seen::kStands;  // the one we reported, whatever its base or our books say
					}
					if (ref->IsDeleted() || BaseIdOf(*ref) != a_item.base || IsCopy(ref.get()) || Drops::IsCopyRef(ref->GetFormID())) {
						return Seen::kGone;  // the ID is something else here now
					}
					return Seen::kStands;
				}
				if (compare.Keeps(a_item.refId, 0) == Keep::kUnseen) {
					return Seen::kUnseen;  // our player placed it: its scrap has its own event
				}
				// A piece that isn't persistent is in memory only while the cell it was built in is loaded, and one moved
				// since keeps that cell: missing means gone only with every cell around its spot loaded long enough to have
				// made its references, while we stand in its settlement's build area (the cells around us are loaded).
				const auto player = RE::PlayerCharacter::GetSingleton();
				const auto here = player ? player->GetParentCell() : nullptr;
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.workshop);
				const auto benchCell = bench ? bench->GetParentCell() : nullptr;
				if (!here || !benchCell) {
					return Seen::kUnseen;  // its workbench isn't loaded here (or a plugin's we lack)
				}
				if (benchCell->IsInterior()) {
					if (benchCell != here || !cellAges.Settled(WorkshopCells::Interior(here->GetFormID()), auditClock)) {
						return Seen::kUnseen;
					}
				} else {
					if (here->IsInterior() || benchCell->worldSpace != here->worldSpace || !here->worldSpace) {
						return Seen::kUnseen;
					}
					const auto space = here->worldSpace->GetFormID();
					for (const auto& [x, y] : WorkshopAudit::Spots(a_item)) {
						if (!cellAges.SettledAround(space, x, y, auditClock)) {
							return Seen::kUnseen;
						}
					}
				}
				return InBuildArea(*bench, player->data.location) ? Seen::kMissing : Seen::kUnseen;
			}
		};

		// A frame's part of the audit: its time goes on while the world is settled, and a round of looks may run. What is
		// gone is reported, in line behind our other reports; a lost piece found standing is reported placed again.
		void AuditFrame(Clock::time_point a_now)
		{
			// A frame longer than this (a hitch, a save) counts as this: the audit's time is the world's, seen running.
			constexpr auto LONGEST_FRAME = std::chrono::milliseconds(250);
			const bool     settled = AuditSettled();
			WorkshopAudit::Round round;
			{
				std::scoped_lock l{ auditLock };
				TakeReported();
				const auto       last = std::exchange(lastAuditFrame, a_now);
				if (!settled) {
					return;
				}
				if (last) {
					auditClock += (std::min)(std::chrono::duration_cast<WorkshopAudit::Duration>(a_now - *last), std::chrono::duration_cast<WorkshopAudit::Duration>(LONGEST_FRAME));
				}
				AuditEngine engine;
				round = audit.Look(engine, auditClock);
			}
			for (const auto& item : round.found) {
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(item.refId) };
				const auto                             bench = SaveGuard::LookUp<RE::TESObjectREFR>(item.workshop);
				if (ref && bench && !RunByAnother(item.workshop) && ReportRef(ref.get(), bench, Protocol::WorkshopOp::kPlaced)) {
					REX::INFO("WorkshopSync: our world has {:08X} (base {:08X}) again, which it had lacked: reported placed, back for everyone", item.refId, item.base);
				}
			}
			if (round.gone.empty()) {
				return;
			}
			const auto& gone = round.gone;
			for (const auto& item : gone) {
				REX::INFO("WorkshopSync: our world has no {:08X} (base {:08X}) the session keeps as ours (a save from before it was built, or a script took it away): reported gone", item.refId,
					item.base);
				compare.Forget(item.refId);
				builtWalk.Forget(item.refId);
			}
			std::scoped_lock l{ outLock };
			for (std::size_t i = 0; i < gone.size(); i += Protocol::MAX_ACTORS_PER_PACKET) {
				const auto end = (std::min)(gone.size(), i + Protocol::MAX_ACTORS_PER_PACKET);
				if (!outgoing.Push({ Protocol::Encode(std::vector<Protocol::WorkshopItem>(gone.begin() + i, gone.begin() + end), Protocol::MessageType::kReportWorkshopGone), 0 })) {
					REX::WARN("WorkshopSync: {} reports wait to be sent; {} pieces our world lacks stay for the others until our next load", outgoing.Size(), gone.size() - i);
					break;
				}
			}
		}

		// ---- What a script builds, or takes away (BenchCompare): the host's game only ---------------------------------

		std::uint32_t staysSaid = 0, scrapsSaid = 0;  // lines in the log, ever (the first 64 of each)
		std::unordered_map<std::uint32_t, Clock::time_point> comparedSince;  // when each piece was last reported placed, for those lines

		struct CompareEngine
		{
			// The piece's links as the game keeps them, for a piece that reads as unlinked (issue 1458): every entry's keyword
			// and target, what the engine's own getter (+282F40, ID 2190303: a quest alias's links before the piece's) answers, and whether
			// the workbench still lists it. Tells a link that was cut from one we read wrong.
			static std::string LinksOf(RE::TESObjectREFR& a_ref, std::uint32_t a_bench)
			{
				std::string entries;
				if (const auto links = a_ref.extraList ? a_ref.extraList->GetByType<RE::ExtraLinkedRef>() : nullptr) {
					for (const auto& link : links->linkedRefs) {
						entries += std::format(" {:08X}>{:08X}", link.keyword ? link.keyword->GetFormID() : 0, LinkedTargets::TargetId(link));
					}
				}
				const auto keyword = RE::TESForm::GetFormByID<RE::BGSKeyword>(WORKSHOP_ITEM_KEYWORD);
				const auto engine = keyword ? LinkedTargets::Linked(a_ref, keyword) : nullptr;
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
				const auto children = bench && bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				bool       listed = false;
				if (children) {
					for (const auto& child : children->linkedChildren) {
						listed = listed || (child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD && child.REFR.get().get() == &a_ref);
					}
				}
				return std::format("links=[{} ] engineBench={:08X} listed={} alias={}", entries, engine ? engine->GetFormID() : 0, listed ? 1 : 0,
					a_ref.extraList && a_ref.extraList->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray) ? 1 : 0);
			}

			// What the comparison reads in a piece it reported, each part by itself, for the log.
			static std::string StateOf(const Protocol::WorkshopItem& a_item, std::uint32_t a_handle)
			{
				const auto        at = comparedSince.find(a_item.refId);
				const std::string age = at != comparedSince.end() ? std::format("{} s", std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - at->second).count()) : "unknown";
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_item.refId) };
				if (!ref) {
					return std::format("inMemory=0 sinceReport={}", age);
				}
				const auto piece = PieceOf(*ref);
				const auto own = ref->GetObjectReference();
				return std::format("inMemory=1 disabled={} deleted={} bench={:08X} (told {:08X}) buildable={} type={} base={:08X} (told {:08X}, its own {:08X}) handle={:08X} (told {:08X}) copy={} dropCopy={} {} sinceReport={}",
					ref->IsDisabled() ? 1 : 0, ref->IsDeleted() ? 1 : 0, piece.bench, a_item.workshop, piece.buildable ? 1 : 0, own ? static_cast<int>(own->GetFormType()) : -1, BaseIdOf(*ref), a_item.base,
					own ? own->GetFormID() : 0, ref->GetHandle().get_handle(), a_handle, piece.copy ? 1 : 0, Drops::IsCopyRef(a_item.refId) ? 1 : 0, LinksOf(*ref, a_item.workshop), age);
			}

			bool Settled(std::uint32_t a_bench)
			{
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
				const auto cell = bench ? bench->GetParentCell() : nullptr;
				if (!cell || !AuditSettled()) {
					return false;
				}
				// By where it stands: a workbench out of doors is persistent, and its own cell is the worldspace's.
				const auto where = cell->IsInterior() ? WorkshopCells::Interior(cell->GetFormID()) :
				                                        WorkshopCells::Where{ SpaceOf(cell), WorkshopCells::Grid(bench->data.location.x), WorkshopCells::Grid(bench->data.location.y) };
				std::scoped_lock l{ auditLock };
				return where.space != 0 && cellAges.Settled(where, auditClock);
			}

			std::optional<std::vector<std::uint32_t>> List(std::uint32_t a_bench)
			{
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
				const auto children = bench && bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					return std::nullopt;
				}
				std::vector<std::uint32_t> ids;
				for (const auto& child : children->linkedChildren) {
					if (child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD) {
						if (const auto ref = child.REFR.get(); ref && Protocol::IsRuntimeRef(ref->GetFormID())) {
							ids.push_back(ref->GetFormID());
						}
					}
				}
				return ids;
			}

			BenchCompare::Look Look(std::uint32_t a_id)
			{
				using BenchCompare::Seen;
				BenchCompare::Look                     look;
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!ref) {
					return look;
				}
				look.handle = ref->GetHandle().get_handle();
				if (InHand(look.handle) || GrabHolds(a_id) || IsPendingPiece(a_id)) {
					look.seen = Seen::kBusy;
					return look;
				}
				const auto base = ref->GetObjectReference();
				look.base = BaseIdOf(*ref);
				look.position[0] = ref->data.location.x;
				look.position[1] = ref->data.location.y;
				look.position[2] = ref->data.location.z;
				look.loose = ref->As<RE::Actor>() || (base && base->Is(RE::ENUM_FORM_ID::kMISC));
				if (look.base == 0) {
					look.seen = Seen::kBusy;  // (a templated turret whose templates can't be followed now)
				} else if (ref->IsDeleted() || IsCopy(ref.get()) || Drops::IsCopyRef(a_id)) {
					look.seen = Seen::kDeleted;
					look.deleted = ref->IsDeleted();
				} else if (!ref->GetParentCell()) {
					look.seen = Seen::kBusy;  // its cell is unloading: found by its ID for a moment yet, with no cell
				} else {
					look.seen = BuiltWalk::Built(PieceOf(*ref)) ? Seen::kStands : Seen::kOff;
				}
				return look;
			}

			bool Container(const Protocol::WorkshopItem& a_item)
			{
				const auto base = RE::TESForm::GetFormByID(a_item.base);
				return !base || base->Is(RE::ENUM_FORM_ID::kCONT);  // an object we can't tell may be one
			}

			void Stays(const Protocol::WorkshopItem& a_item, std::uint32_t a_handle)
			{
				if (staysSaid++ < 64) {
					REX::INFO("WorkshopSync: {} {:08X} reads as off, unlinked, changed or not in memory, but not deleted: it stays for the others. {}",
						Container(a_item) ? "container" : "piece", a_item.refId, StateOf(a_item, a_handle));
				}
			}

			void Braked(std::uint32_t a_bench, std::size_t a_off, std::size_t a_of)
			{
				REX::WARN("WorkshopSync: {} of the {} pieces reported at workbench {:08X} are switched off or unlinked at once, and none of them deleted: not reported gone, looked at again",
					a_off, a_of, a_bench);
			}

			bool Moved(std::uint32_t a_id)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				const auto                             bench = ref ? BenchOf(*ref) : nullptr;
				if (!bench || !ReportRef(ref.get(), bench, Protocol::WorkshopOp::kPlaced)) {
					return false;
				}
				SettleLater(ref.get(), bench);
				CheckWiresLater(ref.get(), bench);
				return true;
			}

			void New(std::uint32_t a_id)
			{
				if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) }) {
					if (const auto actor = ref->As<RE::Actor>(); actor && OursPutAway(*actor)) {
						return;  // a robot of ours put away, or about to be: out of the session (OfferBuilt)
					}
					if (const auto piece = PieceOf(*ref); SharesBuiltAt(piece.bench)) {
						builtWalk.OfferLate(piece);
					}
				}
			}

			bool Scrapped(const Protocol::WorkshopItem& a_item, std::uint32_t a_handle)
			{
				const auto state = StateOf(a_item, a_handle);
				if (!Push(a_item, a_handle)) {
					return false;
				}
				if (scrapsSaid++ < 64) {
					REX::INFO("WorkshopSync: {:08X} reported gone by the comparison with the workbench's list. {}", a_item.refId, state);
				}
				ForgetPlayed(a_item.refId);
				builtWalk.Forget(a_item.refId);
				std::scoped_lock l{ actorPiecesLock };
				actorPieces.erase(a_item.refId);
				return true;
			}

			void Missing(const Protocol::WorkshopItem& a_item)
			{
				std::scoped_lock l{ auditLock };
				TakeReported();
				audit.Add({ a_item });
			}
		};

		// Every game takes what it reported out of the inbox; only the host's compares.
		void CompareFrame(Clock::time_point a_now, bool a_host)
		{
			std::vector<std::pair<Protocol::WorkshopItem, std::uint32_t>> heard;
			{
				std::scoped_lock r{ reportedLock };
				heard.swap(compareInbox);
			}
			if (!a_host) {
				return;
			}
			for (const auto& [item, handle] : heard) {
				if (item.op != Protocol::WorkshopOp::kPlaced) {
					comparedSince.erase(item.refId);
				} else if (comparedSince.size() < BenchCompare::MAX_KNOWN || comparedSince.contains(item.refId)) {
					comparedSince[item.refId] = a_now;
				}
				compare.Reported(item, handle);
				if (item.op == Protocol::WorkshopOp::kScrapped) {
					builtWalk.Forget(item.refId);
				}
			}
			CompareEngine engine;
			compare.Frame(engine, powerBenches, a_now);
		}

		void ClearWalk()
		{
			compare.Clear();
			comparedSince.clear();
			{
				std::scoped_lock r{ reportedLock };
				compareInbox.clear();
			}
			attachedCells.clear();
			walk.Clear();
			builtWalk.Clear();
			builtWorld = 0;
		}

		// Queues the worldspace's persistent references (the workbenches are among them), until they have
		// been walked to the end, and the cells that attached since the last look.
		void QueueWalks(const std::vector<AttachedCell>& a_fresh)
		{
			const auto tes = RE::TES::GetSingleton();
			const auto world = tes && !tes->interiorCell ? tes->worldSpace : nullptr;
			if (world && world->persistentCell) {
				walk.QueueWorld(world->GetFormID());
			}
			for (const auto& cell : a_fresh) {
				walk.QueueCell(cell.id);
			}
		}

		// Walks some of the queued cells (a few hundred references a frame) and reports some of what was
		// found, at the walk's own pace.
		void WalkAndSend(Clock::time_point a_now, bool a_host)
		{
			WalkEngine engine{ .host = a_host };
			if (const auto round = walk.WalkSome(engine); round && (round->counts.deleted > 0 || round->counts.benches > 0)) {
				REX::INFO("WorkshopSync: walked {} references: {} switched off, {} of them deleted; {} new workbenches; {} scraps to report, {} in no build area seen",
					round->counts.refs, round->counts.disabled, round->counts.deleted, round->counts.benches, round->toSend, round->waiting);
			}
			const auto elapsed = lastSend == Clock::time_point{} ? 0.0 : std::chrono::duration<double>(a_now - lastSend).count();
			lastSend = a_now;
			walk.SendSome(engine, elapsed);
		}

		// Another player's report, its turn come (see WorkshopApply::Apply).
		void ApplyNow(const Key& a_key, const Protocol::WorkshopItem& a_item);
		void ForgetStatesOf(const Key& a_key);  // a friend's piece scrapped (WorkshopApply::ForgetStates)

		// ---- Power: which pieces are powered, across games ----------------------------------------------

		WorkshopPower::Reporter reporter;  // our pieces with power
		WorkshopPower::Mirror   mirror;    // what friends' games say of theirs
		WorkshopPower::Placed   placedPieces;  // what the host's game says of the pieces the plugins placed at its settlements
		WorkshopPower::Strays   strays;    // friends' copies our save holds that no session keeps, shown unpowered
		Clock::time_point       nextPowerAudit{};
		std::uint32_t           powerSent = 0;     // entries sent
		std::uint32_t           powerReceived = 0;  // entries received
		std::uint32_t           powerShown = 0;     // copies shown powered or not
		std::int64_t            pollUsMax = 0;
		std::uint32_t           benchWorld = 0;     // the worldspace whose persistent cell was looked over for workbenches

		// The workbenches among the cell's references, with their workshop data or not yet: a settlement's workbench gets its data
		// the first time workshop mode is used there (PowerBenches looks again each time).
		void NoteBenchesIn(RE::TESObjectCELL* a_cell)
		{
			if (!a_cell) {
				return;
			}
			std::vector<std::uint32_t> found;
			{
				const RE::BSAutoLock l{ a_cell->spinLock };
				for (const auto& ref : a_cell->references) {
					if (ref && IsWorkbenchAnchor(ref.get())) {
						found.push_back(ref->GetFormID());
					}
				}
			}
			powerBenches.insert(found.begin(), found.end());
		}

		void NoteBenches(const std::vector<AttachedCell>& a_fresh)
		{
			const auto tes = RE::TES::GetSingleton();
			const auto world = tes && !tes->interiorCell ? tes->worldSpace : nullptr;
			if (world && world->persistentCell && world->GetFormID() != benchWorld) {
				benchWorld = world->GetFormID();
				NoteBenchesIn(world->persistentCell);
			}
			for (const auto& cell : a_fresh) {
				const auto found = RE::TESForm::GetFormByID<RE::TESObjectCELL>(cell.id);
				if (found && found->IsAttached()) {
					NoteBenchesIn(found);
				}
			}
		}

		// Whether the reference takes, makes or carries power.
		bool IsPowerPiece(const RE::TESObjectREFR& a_ref)
		{
			using generates_t = bool (*)(const RE::TESObjectREFR&);
			static Runtime::Relocation<generates_t> generates{ ITEM_GENERATES_POWER };
			return RE::PowerUtils::ItemIsPowerReceiver(&a_ref) || RE::PowerUtils::ItemIsPowerConnection(&a_ref) || generates(a_ref);
		}

		bool Serves();
		bool OwnBench(RE::TESObjectREFR* a_bench);
		bool HostsReport(std::uint32_t a_player);

		// A piece whose power friends are told: one we built (made at runtime), of which their games have a copy, or, in the
		// host's game, one the plugins placed at a settlement of the host's (WorkshopPower::Placed). Standing, one of a
		// workbench's workshop items, with power, and no wire, actor (a turret: its copy isn't shown powered) or copy.
		bool OwnPowerPiece(RE::TESObjectREFR& a_ref)
		{
			const auto base = a_ref.GetObjectReference();
			const auto id = a_ref.GetFormID();
			return (Protocol::IsRuntimeRef(id) || (Protocol::IsShareableRef(id) && Serves() && HostsBench(BenchOf(a_ref)))) && base && !IsWire(base) && !a_ref.As<RE::Actor>() && !a_ref.IsDisabled() && !a_ref.IsDeleted() &&
			       !IsCopy(&a_ref) && BenchOf(a_ref) && IsPowerPiece(a_ref);
		}

		// Our pieces with power, from the workshop items each workbench lists.
		void TrackOwnPower()
		{
			for (const auto bench : PowerBenches()) {
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				const bool                 placedToo = Serves() && HostsBench(bench);
				std::vector<std::uint32_t> ids;
				for (const auto& child : children->linkedChildren) {
					const auto ref = child.REFR.get();
					if (ref && child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD && !reporter.Tracks(ref->GetFormID()) &&
						(Protocol::IsRuntimeRef(ref->GetFormID()) || (placedToo && Protocol::IsShareableRef(ref->GetFormID())))) {
						ids.push_back(ref->GetFormID());
					}
				}
				for (const auto id : ids) {
					if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(id) }; ref && OwnPowerPiece(*ref)) {
						reporter.Track(id);
					}
				}
			}
		}

		struct ReporterEngine
		{
			std::optional<bool> Powered(std::uint32_t a_id)
			{
				using powered_t = bool (*)(RE::TESObjectREFR&);
				static Runtime::Relocation<powered_t>      isPowered{ IS_POWERED };
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!ref || !OwnPowerPiece(*ref)) {
					return std::nullopt;
				}
				return isPowered(*ref);
			}
		};

		void SendPower(Clock::time_point a_now)
		{
			const auto     start = Clock::now();
			ReporterEngine engine;
			const auto     entries = reporter.Poll(engine, a_now);
			pollUsMax = (std::max)(pollUsMax, std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
			for (auto& chunk : WorkshopPower::Chunks(entries)) {
				const auto count = chunk.size();
				std::scoped_lock l{ outLock };
				if (outgoing.Push({ Protocol::Encode(Protocol::PowerStates{ 0, std::move(chunk) }, Protocol::MessageType::kReportWorkshopPower), 0 })) {
					powerSent += static_cast<std::uint32_t>(count);
				}
			}
		}

		std::uint32_t graphRefused = 0;  // shows a copy's loaded graph didn't take and wasn't showing already (a try spent)
		std::uint32_t graphAlready = 0;  // shows a copy's loaded graph refused because it showed that already (WorkshopPower::RefusalShows)
		std::uint32_t graphWaits = 0;    // looks at a copy whose graph wasn't loaded yet (waited for, no try spent)
		std::uint32_t showsLogged = 0;   // shows written to the log (the first SHOWS_LOGGED of a session)
		constexpr std::uint32_t SHOWS_LOGGED = 32;

		bool IsLightBase(const RE::TESObjectREFR& a_ref)
		{
			const auto base = a_ref.GetObjectReference();
			return base && base->GetFormType() == RE::ENUM_FORM_ID::kLIGH;
		}

		// Whether the copy's model names an animation graph (a NIF's BSBehaviorGraphExtraData, "BGED"): the game loads
		// that graph after the 3D, on its own.
		bool NamesGraph(const RE::NiAVObject& a_model)
		{
			static const RE::BSFixedString& bged = *new RE::BSFixedString{ "BGED" };
			return a_model.HasExtraData(bged);
		}

		// The copy's loaded graph (its manager's first), or 0 while there is none.
		std::uintptr_t LoadedGraph(const RE::TESObjectREFR& a_ref)
		{
			RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
			if (!a_ref.GetAnimationGraphManagerImpl(manager) || !manager || manager->graph.size() == 0) {
				return 0;
			}
			return reinterpret_cast<std::uintptr_t>(manager->graph[0].get());
		}

		// A friend's piece shown powered or not, as the game's own powering shows one (Workshop's power handler, 2195089),
		// without the handler itself: that fires the power events, and the scripts on a copy (a workshop object's, a radio
		// beacon's) would act on them as if it were ours.
		//
		// A light (LIGH: the light bulb, the industrial light) is lit by switching its light (SwitchLight, which the handler
		// calls and which does nothing for any other form). Every other piece, the activator lights among them (the
		// construction light, the light box, the high-tech lights, the strobe), shows its power through its animation graph,
		// told "Powered" or "Unpowered". False while it has no 3D, or when its graph is loaded and doesn't take the event
		// and isn't showing it already (Mirror tries again); a piece with no graph and no light has nothing more to show. A
		// graph refuses an event it has no move for from where it stands: one that refuses "Unpowered" is dark already, and
		// one that refuses "Powered" lit already, unless we told it the other way (it may still be turning): see
		// WorkshopPower::RefusalShows.
		//
		// A light's base may make its light only while Workshop::IsPowered says the reference is powered (the light bulb's
		// does): no copy is ever, so its light is made only because it is in litCopies (LightPoweredHook), which it is put in
		// before its light is switched on, and taken out of before it is switched off. The switch is asked for only when the
		// light isn't as wanted (SwitchLight with "off" makes a light where there is none) and is done a frame later (a task):
		// a light shown on while the removal asked for a moment before is still to come goes dark after all, which the
		// Mirror sees (Holds) and shows again.
		//
		// For a save (a_forSave), a light's light is let be and only its graph is shown unpowered: the light (ExtraLight) is
		// the game's at runtime and no save keeps it, and a load makes it again only for one in litCopies, which the load
		// empties (BeforeLoad). Switching it off and on around the save is what left the rig's bulb dark at every other save:
		// the off's removal ran after the on, which found the light still there.
		//
		// A conveyor belt (Contraptions Workshop's belts: the engine's conveyor on the reference, made running with its 3D
		// when the model asks for one, +50A47B, or by a script's ApplyConveyorBelt) runs or stops only as Papyrus says
		// (ConveyorBeltOn: nothing native calls it, and the power handler doesn't touch it), so by the belt's own script on
		// the power events, which a copy never gets. A copy's belt stayed as its script left it, whatever its builder's game
		// said (a 0.11.1 report: conveyors built and powered, not running on the friend's screen). Now it is set as
		// ConveyorBeltOn sets it (its native, at once, no events), for a save's hush too (unlike a light's light: nothing is
		// left to run after it). Its script may set it again after our show (a copy is never powered for it): Holds sees
		// that and the Mirror shows it again.
		using Took = WorkshopPower::Took;

		// What we last told each copy's graph. Emptied with the copies (Reset, a load, the world gone); a copy's entry goes
		// with it.
		WorkshopPower::GraphsTold graphsTold;

		void ForgetGraphTold(std::uint32_t a_copy) { graphsTold.Forget(a_copy); }

		void SetLit(std::uint32_t a_copy, bool a_lit)
		{
			std::scoped_lock l{ litLock };
			if (a_lit) {
				litCopies.insert(a_copy);
			} else {
				litCopies.erase(a_copy);
			}
		}

		bool HasLight(const RE::TESObjectREFR& a_ref)
		{
			return a_ref.extraList && a_ref.extraList->HasType(RE::EXTRA_DATA_TYPE::kLight);
		}

		std::uint32_t beltsSwitched = 0;  // copies' conveyor belts set running or stopped (ShowPoweredHow)

		// Whether the reference's conveyor belt runs, or none if it has none (no init actions, or none a conveyor). Its
		// extra data's lock is taken by the engine's find, as Papyrus's ConveyorBeltOn and IsConveyorBeltOn take it.
		std::optional<bool> BeltRuns(RE::TESObjectREFR& a_ref)
		{
			using find_t = void* (*)(RE::TESObjectREFR&);
			using runs_t = bool (*)(RE::TESObjectREFR&);
			static REL::Relocation<find_t> find{ FIND_CONVEYOR_BELT };
			static REL::Relocation<runs_t> runs{ CONVEYOR_BELT_RUNS };
			if (!a_ref.extraList || !a_ref.extraList->HasType(RE::EXTRA_DATA_TYPE::kInitActions) || !find(a_ref)) {
				return std::nullopt;
			}
			return runs(a_ref);
		}

		// Sets the reference's conveyor belt running or stopped, if it has one: false if it has none.
		bool SetBelt(RE::TESObjectREFR& a_ref, bool a_on)
		{
			using set_t = bool (*)(RE::TESObjectREFR&, bool);
			static REL::Relocation<set_t> set{ SET_CONVEYOR_BELT };
			const auto runs = BeltRuns(a_ref);
			if (!runs) {
				return false;
			}
			if (*runs != a_on && set(a_ref, a_on)) {
				++beltsSwitched;
			}
			return true;
		}

		Took ShowPoweredHow(RE::TESObjectREFR& a_copy, bool a_on, bool a_forSave = false)
		{
			static const RE::BSFixedString&       powered = *new RE::BSFixedString{ "Powered" };
			static const RE::BSFixedString&       unpowered = *new RE::BSFixedString{ "Unpowered" };
			using switch_t = void (*)(RE::TESObjectREFR&, bool);
			static Runtime::Relocation<switch_t>      switchLight{ SWITCH_LIGHT };
			WorkshopPower::ShowParts parts;
			parts.model = a_copy.Get3D() != nullptr;
			if (!parts.model) {
				return WorkshopPower::Outcome(parts, a_on);
			}
			// A copy that is an actor (a turret, a robot) is shown only once the engine has its graph settled (Equipment::ReadyForGraph);
			// until then it counts as one with no model yet, which is tried again.
			if (const auto copyActor = a_copy.As<RE::Actor>(); copyActor && !Equipment::ReadyForGraph(copyActor, "workshop power graph event")) {
				parts.model = false;
				return WorkshopPower::Outcome(parts, a_on);
			}
			const auto id = a_copy.GetFormID();
			parts.light = IsLightBase(a_copy);
			if (parts.light && !a_forSave) {
				if (IsCopy(&a_copy)) {
					SetLit(id, a_on);  // first: switching it on makes its light, which asks LightPoweredHook
				}
				if (HasLight(a_copy) != a_on) {
					switchLight(a_copy, !a_on);
				}
			}
			parts.belt = !parts.light && SetBelt(a_copy, a_on);
			const auto graph = LoadedGraph(a_copy);
			parts.graph = graph != 0;
			if (parts.graph) {
				parts.graphTook = a_copy.NotifyAnimationGraphImpl(a_on ? powered : unpowered);
				if (parts.graphTook) {
					graphsTold.Took(id, graph, a_on);
				} else if (graphsTold.Refused(id, graph, a_on)) {
					parts.alreadyShows = true;
					++graphAlready;
				}
			}
			const auto took = WorkshopPower::Outcome(parts, a_on);
			if (took == Took::kRefused) {
				++graphRefused;
			}
			return took;
		}

		bool ShowPowered(RE::TESObjectREFR& a_copy, bool a_on)
		{
			return WorkshopPower::ShowCounts(ShowPoweredHow(a_copy, a_on));
		}

		// A copy's 3D as shows of its power go by it (WorkshopPower::Drawing): see MirrorEngine::Drawn.
		std::uintptr_t DrawingOf(RE::TESObjectREFR& a_ref)
		{
			const auto model = a_ref.Get3D();
			if (!model) {
				return 0;
			}
			const bool namesGraph = !IsLightBase(a_ref) && NamesGraph(*model);
			const auto graph = LoadedGraph(a_ref);
			if (model->parent && namesGraph && graph == 0) {
				++graphWaits;
			}
			return WorkshopPower::Drawing(reinterpret_cast<std::uintptr_t>(model), model->parent != nullptr, namesGraph, graph);
		}

		// The save's hush (BeforeSave), for its log line: what the game made of each copy shown unpowered (by Took), how long
		// the longest took, and, while the dev channel asks (`wspower hushlog on`), a line for each copy before it is touched,
		// so a crash in the middle of one names the copy in the log's last line.
		constexpr std::size_t                 TOOK_KINDS = 8;  // WorkshopPower::Took's values
		std::array<std::uint32_t, TOOK_KINDS> hushTook{};      // the last save's hush
		std::int64_t                          hushUsLast = 0;
		std::int64_t                          hushUsMax = 0;
		bool                                  hushLogEach = false;

		struct MirrorEngine
		{
			bool forSave = false;  // shows for a save's hush (ShowPoweredHow: a light's light is let be)

			RE::NiPointer<RE::TESObjectREFR> CopyOf(const WorkshopPower::Key& a_key)
			{
				const auto it = copies.find(a_key);
				auto       ref = it != copies.end() ? Live(it->second) : RE::NiPointer<RE::TESObjectREFR>{};
				if (!ref || !IsCopy(ref.get()) || ref->As<RE::Actor>() || ref->IsDisabled()) {
					return {};
				}
				return ref;
			}

			// Not drawn while its 3D isn't in the scene yet (no parent node), nor while the graph its model names isn't
			// loaded yet (a light's isn't waited for: its light is what's switched): nothing it is shown would hold, and
			// Mirror waits for it without spending a try, however long its cell or its graph takes to come in. Drawn anew
			// when its graph is made anew, too: a new graph starts unpowered (WorkshopPower::Drawing).
			std::uintptr_t Drawn(const WorkshopPower::Key& a_key)
			{
				const auto ref = CopyOf(a_key);
				return ref ? DrawingOf(*ref) : 0;
			}

			// A light's light there while it is shown on, and gone while shown off; a conveyor belt running while shown on,
			// and stopped while shown off (its own script may have set it since); anything else holds what it was shown (its
			// graph keeps it; one drawn anew is Drawn's).
			bool Holds(const WorkshopPower::Key& a_key, bool a_on)
			{
				const auto ref = CopyOf(a_key);
				if (!ref || !ref->Get3D()) {
					return true;
				}
				if (IsLightBase(*ref)) {
					// For a save a light's light is let be (ShowPoweredHow: no save keeps it), so the hush never asks after it.
					return forSave || WorkshopPower::StillShows(HasLight(*ref), std::nullopt, a_on);
				}
				return WorkshopPower::StillShows(std::nullopt, BeltRuns(*ref), a_on);
			}

			bool Show(const WorkshopPower::Key& a_key, bool a_on)
			{
				const auto ref = CopyOf(a_key);
				if (!ref) {
					return false;
				}
				if (forSave && hushLogEach) {
					const auto base = ref->GetObjectReference();
					const auto cell = ref->GetParentCell();
					REX::INFO("WorkshopSync: hush: friend's piece {:08X} (player {} piece {:08X}, base {:08X}, cell {:08X}, graph {}) to be shown off for the save", ref->GetFormID(),
						a_key.first, a_key.second, base ? base->GetFormID() : 0, cell ? cell->GetFormID() : 0, LoadedGraph(*ref) != 0 ? "loaded" : "none");
				}
				const auto took = ShowPoweredHow(*ref, a_on, forSave);
				if (forSave && static_cast<std::size_t>(took) < TOOK_KINDS) {
					++hushTook[static_cast<std::size_t>(took)];
				}
				if (showsLogged < SHOWS_LOGGED && took != Took::kNoModel) {
					++showsLogged;
					static constexpr std::array<const char*, 8> how{ "no 3D", "light switched", "graph took", "graph refused (tried again)", "no light, belt or graph",
						"graph dark already (never lit)", "graph lit already", "belt set" };
					REX::INFO("WorkshopSync: friend's piece {:08X} (player {} piece {:08X}) shown {}: {}", ref->GetFormID(), a_key.first, a_key.second, a_on ? "on" : "off",
						how[static_cast<std::size_t>(took)]);
				}
				if (!WorkshopPower::ShowCounts(took)) {
					return false;
				}
				++powerShown;
				return true;
			}
		};

		// A friend's copy our save holds that no session keeps (WorkshopPower::Strays): marked as every copy is (the block
		// keyword, saved with it), made at runtime, no copy we keep or wait to delete, no piece of ours (linked to a workbench,
		// or a workbench), no actor (a turret) and no drop's copy, and one with power to show: a generator, a light, a pylon.
		// Within STRAY_RANGE of the player: a sound is heard from no further.
		constexpr float STRAY_RANGE = 8192.0f;

		struct StrayEngine
		{
			std::vector<std::uint32_t> Found()
			{
				std::vector<std::uint32_t> found;
				const auto                 tes = RE::TES::GetSingleton();
				const auto                 player = RE::PlayerCharacter::GetSingleton();
				if (!tes || !player) {
					return found;
				}
				tes->ForEachReferenceInRange(player->data.location, STRAY_RANGE, [&](RE::TESObjectREFR* a_ref) {
					if (a_ref && Protocol::IsRuntimeRef(a_ref->GetFormID()) && !a_ref->IsDisabled() && !a_ref->IsDeleted() && !a_ref->As<RE::Actor>() && !IsCopy(a_ref) &&
						!InGraveyard(a_ref) && !Drops::IsCopyRef(a_ref->GetFormID()) && Blocked(*a_ref) && !IsWorkshopObject(a_ref) && IsPowerPiece(*a_ref)) {
						found.push_back(a_ref->GetFormID());
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
				std::ranges::sort(found);
				return found;
			}

			std::uintptr_t Drawn(std::uint32_t a_id)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
				return ref ? DrawingOf(*ref) : 0;
			}

			bool Show(std::uint32_t a_id)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
				if (!ref) {
					return false;
				}
				const auto took = ShowPoweredHow(*ref, false);
				if (!WorkshopPower::ShowCounts(took)) {
					return false;
				}
				const auto base = ref->GetObjectReference();
				REX::INFO("WorkshopSync: stray copy {:08X} (base {:08X}) that no session keeps shown unpowered (an older save's, or a piece its builder no longer has): {}", a_id,
					base ? base->GetFormID() : 0, took == WorkshopPower::Took::kDark ? "dark already" : "took it");
				return true;
			}
		};

		// In a session and out of one: a stray is the save's, whoever is here.
		void HushStrays(Clock::time_point a_now)
		{
			if (!AuditSettled()) {
				return;
			}
			StrayEngine engine;
			strays.Sweep(engine, a_now);
		}

		struct PlacedEngine
		{
			// One of our workbench's pieces with power, here and no copy.
			static RE::NiPointer<RE::TESObjectREFR> Find(std::uint32_t a_id)
			{
				RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!ref || ref->IsDisabled() || ref->IsDeleted() || ref->As<RE::Actor>() || IsCopy(ref.get()) || !BenchOf(*ref) || !IsPowerPiece(*ref)) {
					return {};
				}
				return ref;
			}

			std::uintptr_t Drawn(std::uint32_t a_id)
			{
				const auto ref = Find(a_id);
				return ref ? DrawingOf(*ref) : 0;
			}

			bool OwnPowered(std::uint32_t a_id)
			{
				using powered_t = bool (*)(RE::TESObjectREFR&);
				static Runtime::Relocation<powered_t> isPowered{ IS_POWERED };
				const auto                        ref = Find(a_id);
				return ref && isPowered(*ref);
			}

			void Tell(std::uint32_t a_id, bool a_on)
			{
				using handler_t = void (*)(RE::TESObjectREFR&, bool);
				static Runtime::Relocation<handler_t> handler{ POWER_HANDLER };
				if (const auto ref = Find(a_id)) {
					REX::INFO("WorkshopSync: {:08X}, a piece of the host's settlement every game has: the host's game {} it, and so does ours", a_id, a_on ? "powers" : "no longer powers");
					handler(*ref, !a_on);
				}
			}

			void Show(std::uint32_t a_id)
			{
				if (const auto ref = Find(a_id)) {
					ShowPowered(*ref, true);
				}
			}
		};

		void PowerFrame(Clock::time_point a_now)
		{
			PlacedEngine placedEngine;
			placedPieces.Refresh(placedEngine, a_now);
			if (a_now >= nextPowerAudit) {
				nextPowerAudit = a_now + WorkshopPower::AUDIT_EVERY;
				AuditPower("session");
				TrackOwnPower();
			}
			SendPower(a_now);
			MirrorEngine engine;
			mirror.Refresh(engine, a_now);
			HushStrays(a_now);
		}

		// ---- Damage: how wrecked each piece is, as its builder's game has it (WorkshopDamage.h) -----------

		WorkshopDamage::Reporter damageReporter;         // our own pieces that can be damaged
		WorkshopDamage::Mirror   damageMirror;           // what friends' games say of theirs
		bool                     damageMirrorOn = true;  // the dev channel's `wsdamage mirror off`: copies left as our own game has them
		bool                     repairsOn = true;       // the dev channel's `wsdamage repairs off`: the host's game refuses friends' repairs (as its setting off does)
		Clock::time_point        nextDamageTrack{};
		std::uint32_t            damageSent = 0;       // entries sent
		std::uint32_t            damageReceived = 0;   // entries received
		std::uint32_t            damageLogged = 0;     // shows logged (the first few)
		std::uint32_t            copiesBack = 0;       // copies our own game's damage took away, switched back on as their builder's piece stands
		std::set<WorkshopDamage::Key> copiesLost;      // ...taken away and deleted by our engine: left gone (DamageEngine::CopyFor)
		std::uint32_t            repairsAsked = 0;     // a friend's Accept on a wrecked copy: asked of the host, nothing repaired here
		std::atomic<std::uint32_t> repairsNotAsked{ 0 };  // ...not asked (the host's setting off, something asked of that piece already; counted on the UI's thread too)
		std::uint32_t            repairsServed = 0;    // the host's side: pieces repaired for a friend, paid from the workbench
		std::uint32_t            repairsUnpaid = 0;    // ...refused: the workbench lacked the materials
		std::uint32_t            repairsRefunded = 0;  // ...served, but the engine left the piece wrecked: the payment given back
		constexpr std::uint32_t  DAMAGE_LOG_MAX = 40;

		// A turret whose down and up are shared: an essential one (it goes down, it doesn't die, and the engine's repair raises it
		// but resurrects nothing). Reads only, any thread: the engine reads the same from the menu's.
		RE::Actor* TurretOf(RE::TESObjectREFR& a_ref)
		{
			const auto actor = a_ref.As<RE::Actor>();
			return actor && IsTurretBase(BaseIdOf(a_ref)) && WorldSync::IsEssential(actor) ? actor : nullptr;
		}

		float TurretHealth(RE::Actor& a_turret)
		{
			const auto info = RE::ActorValue::GetSingleton()->health;
			return info ? static_cast<RE::ActorValueOwner&>(a_turret).GetActorValue(*info) : 0.0f;
		}

		// Down as the engine's Workshop::ItemNeedsRepair has it for a turret.
		bool TurretIsDown(RE::Actor& a_turret) { return WorkshopDamage::TurretDown(TurretHealth(a_turret), a_turret.IsDead(false)); }

		// Dead for good, not only down (WorkshopDamage::TurretGone).
		bool TurretIsGone(RE::Actor& a_turret) { return WorkshopDamage::TurretGone(static_cast<std::uint32_t>(static_cast<RE::ActorState&>(a_turret).lifeState)); }

		// The engine's essential-down, entered (true) or left with full health (false, only from that state): Downed.cpp.
		void TurretEssentialDown(RE::Actor& a_turret, bool a_down)
		{
			using func_t = void (*)(RE::Actor*, bool);
			static REL::Relocation<func_t> essentialDown{ REL::ID{ 2230033 } };
			essentialDown(&a_turret, a_down);
		}

		// Healed whole by hand, for a life state the engine's own way up doesn't heal from.
		void HealTurret(RE::Actor& a_turret)
		{
			if (const auto info = RE::ActorValue::GetSingleton()->health) {
				static_cast<RE::ActorValueOwner&>(a_turret).RestoreActorValue(*info, 1.0e6f);
			}
		}

		// Taken down as the engine's damage leaves one: no health, essential-down.
		bool TakeTurretDown(RE::Actor& a_turret)
		{
			MainThread::Assert("WorkshopSync::TakeTurretDown");
			const auto info = RE::ActorValue::GetSingleton()->health;
			if (!info || TurretIsGone(a_turret)) {
				return false;
			}
			if (const auto now = TurretHealth(a_turret); now > 0.0f) {
				static_cast<RE::ActorValueOwner&>(a_turret).ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *info, -(now + 1.0f));
			}
			const auto state = static_cast<RE::ACTOR_LIFE_STATE>(static_cast<RE::ActorState&>(a_turret).lifeState);
			if (state != RE::ACTOR_LIFE_STATE::kEssentialDown && state != RE::ACTOR_LIFE_STATE::kUnconscious) {
				TurretEssentialDown(a_turret, true);  // the health alone may not have done it
			}
			return TurretIsDown(a_turret);
		}

		// Raised as the engine's Workshop::Repair raises one, without the workbench's event and recount (a copy has none).
		bool RaiseTurret(RE::Actor& a_turret)
		{
			MainThread::Assert("WorkshopSync::RaiseTurret");
			if (TurretIsGone(a_turret)) {
				return false;  // nothing here resurrects
			}
			if (static_cast<RE::ACTOR_LIFE_STATE>(static_cast<RE::ActorState&>(a_turret).lifeState) == RE::ACTOR_LIFE_STATE::kUnconscious) {
				a_turret.SetLifeState(RE::ACTOR_LIFE_STATE::kEssentialDown);
			}
			TurretEssentialDown(a_turret, false);
			if (TurretIsDown(a_turret)) {
				HealTurret(a_turret);
			}
			a_turret.StopCombat();
			return !TurretIsDown(a_turret);
		}

		// What workshop mode's Repair is for: a wrecked piece, or a turret that is down.
		bool NeedsRepair(RE::TESObjectREFR& a_ref)
		{
			if (!a_ref.As<RE::Actor>()) {
				return Destructibles::PieceNeedsRepair(a_ref);
			}
			const auto turret = TurretOf(a_ref);
			return turret && TurretIsDown(*turret);
		}

		// A piece of ours whose damage is ours to tell: one we built (made at runtime), standing, one of a workbench's
		// workshop items, and no wire, actor or copy. a_turrets: a turret too (its damage is ours to tell; its use and its
		// animation are an actor's).
		bool OwnPiece(RE::TESObjectREFR& a_ref, bool a_turrets = false, bool a_racks = false)
		{
			const auto base = a_ref.GetObjectReference();
			return Protocol::IsRuntimeRef(a_ref.GetFormID()) && base && !IsWire(base) && !a_ref.IsDisabled() && !a_ref.IsDeleted() && !IsCopy(&a_ref) && BenchOf(a_ref) &&
			       (!a_ref.As<RE::Actor>() || (a_turrets && TurretOf(a_ref)) || (a_racks && IsRackBase(base)));
		}

		// A reference's damage as a message carries it (a turret's: down or up; none for any other actor); a_destructible: whether its base has stages.
		std::optional<WorkshopDamage::State> DamageOf(RE::TESObjectREFR* a_ref, bool* a_destructible = nullptr)
		{
			if (a_ref && a_ref->As<RE::Actor>()) {
				const auto turret = TurretOf(*a_ref);
				if (!turret) {
					return std::nullopt;
				}
				if (a_destructible) {
					*a_destructible = true;  // it can go down: always followed
				}
				return WorkshopDamage::TurretState(TurretIsDown(*turret));
			}
			const auto piece = Destructibles::PieceStateOf(a_ref);
			if (!piece) {
				return std::nullopt;
			}
			if (a_destructible) {
				*a_destructible = piece->destructible;
			}
			WorkshopDamage::State state;
			state.destroyed = piece->destroyed;
			if (!(piece->health < 0.0f)) {
				state.health = std::isfinite(piece->health) ? (std::min)(piece->health, Protocol::MAX_PIECE_HEALTH) : 0.0f;
			}
			return state;
		}

		// Our pieces that can be damaged (their base has destruction stages) or are (the destroyed flag: a crop has no
		// stages), or that went away while we had said them damaged, from the workshop items each workbench lists. Everything else we built is looked at again each time:
		// a few reads a piece.
		void TrackOwnDamage()
		{
			for (const auto bench : PowerBenches()) {
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				std::vector<std::uint32_t> ids;
				for (const auto& child : children->linkedChildren) {
					const auto ref = child.REFR.get();
					if (ref && child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD && Protocol::IsRuntimeRef(ref->GetFormID()) && !damageReporter.Tracks(ref->GetFormID())) {
						ids.push_back(ref->GetFormID());
					}
				}
				for (const auto id : ids) {
					const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(id) };
					if (!ref || !OwnPiece(*ref, true)) {
						continue;
					}
					bool       destructible = false;
					const auto state = DamageOf(ref.get(), &destructible);
					if (state && (destructible || !WorkshopDamage::Whole(*state) || damageReporter.LostDamaged(id))) {
						damageReporter.Track(id);
					}
				}
			}
		}

		struct DamageReporterEngine
		{
			// A tracked piece stays one while it is ours and stands, whatever its base says now: one flagged destroyed with
			// no stages is told whole again once repaired.
			std::optional<WorkshopDamage::State> Read(std::uint32_t a_id)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!ref || !OwnPiece(*ref, true)) {
					return std::nullopt;
				}
				return DamageOf(ref.get());
			}
		};

		void SendDamage(Clock::time_point a_now)
		{
			DamageReporterEngine engine;
			const auto           entries = damageReporter.Poll(engine, a_now);
			for (auto& chunk : WorkshopDamage::Chunks(entries)) {
				const auto count = chunk.size();
				std::scoped_lock l{ outLock };
				if (outgoing.Push({ Protocol::Encode(Protocol::PieceDamages{ 0, std::move(chunk) }, Protocol::MessageType::kReportWorkshopDamage), 0 })) {
					damageSent += static_cast<std::uint32_t>(count);
				}
			}
		}

		std::string HealthText(const WorkshopDamage::State& a_state)
		{
			return WorkshopDamage::HasHealth(a_state) ? std::format("{:.1f}", a_state.health) : std::string{ "none" };
		}

		struct DamageEngine
		{
			// Our copy of a piece as the mirror may show it: a live copy that stands, or one a destruction stage of our own
			// game's took away (switched off by our engine: a_away). Not one off for anything else (buried, retired, off for a
			// new model). One our engine also deleted as it took it away (as it does a barrel) is left gone: switching a
			// deleted runtime reference back on is not something the engine is known to take, so it stays gone until its
			// copies are made again (the next load); logged once a piece.
			RE::NiPointer<RE::TESObjectREFR> CopyFor(const WorkshopDamage::Key& a_key, bool& a_away)
			{
				a_away = false;
				const auto it = copies.find(a_key);
				auto       ref = it != copies.end() ? Live(it->second) : RE::NiPointer<RE::TESObjectREFR>{};
				if (!ref || !IsCopy(ref.get())) {
					return {};
				}
				if (ref->As<RE::Actor>()) {  // (a turret is never switched off by its own damage)
					return !ref->IsDisabled() && TurretOf(*ref) ? ref : RE::NiPointer<RE::TESObjectREFR>{};
				}
				if (!ref->IsDisabled()) {
					return ref;
				}
				if (retired.Has(ref->GetFormID(), HandleOf(ref->GetFormID()))) {
					return {};  // the power audit switched it off (Retire): never back on, whatever its damage
				}
				switch (Destructibles::TakenAwayByDamage(ref.get())) {
				case Destructibles::TakenAway::kOff:
					a_away = true;
					return ref;
				case Destructibles::TakenAway::kDeleted:
					if (copiesLost.size() < WorkshopDamage::MAX_MIRRORED && copiesLost.insert(a_key).second) {
						REX::WARN("WorkshopSync: damage: our copy {:08X} of player {}'s {:08X} was taken away and deleted by a destruction stage of our own game's; it stays gone until the copies are made again",
							ref->GetFormID(), a_key.first, a_key.second);
					}
					return {};
				default:
					return {};
				}
			}

			// Our copy's damage as the engine has it. None while we have no copy to show it on, or its 3D isn't loaded (its
			// cell is away, or its model is loading again after a wreck): waited for, no show spent. A copy our own damage
			// took away has no 3D and is read all the same.
			std::optional<WorkshopDamage::State> Shown(const WorkshopDamage::Key& a_key)
			{
				bool       away = false;
				const auto ref = CopyFor(a_key, away);
				if (!ref || (!away && !ref->Get3D())) {
					return std::nullopt;
				}
				return DamageOf(ref.get());
			}

			bool Show(const WorkshopDamage::Key& a_key, WorkshopDamage::Step a_step, const WorkshopDamage::State& a_wanted)
			{
				bool       away = false;
				const auto ref = CopyFor(a_key, away);
				if (!ref) {
					return false;
				}
				if (const auto turret = ref->As<RE::Actor>()) {
					const auto show = WorkshopDamage::TurretShowFor(a_step, a_wanted);
					const bool shown = show == WorkshopDamage::TurretShow::kNothing || (show == WorkshopDamage::TurretShow::kDown ? TakeTurretDown(*turret) : RaiseTurret(*turret));
					if (damageLogged < DAMAGE_LOG_MAX) {
						++damageLogged;
						REX::INFO("WorkshopSync: damage: our turret copy {:08X} of player {}'s {:08X} {} as its builder's{}", ref->GetFormID(), a_key.first, a_key.second,
							a_wanted.destroyed ? "taken down" : "raised", shown ? "" : ": the copy didn't take it");
					}
					return shown;
				}
				bool done = true;
				if (a_step == WorkshopDamage::Step::kMend || a_step == WorkshopDamage::Step::kMendThenLower) {
					done = Destructibles::MendPiece(ref.get());
				}
				if (a_step == WorkshopDamage::Step::kLower || a_step == WorkshopDamage::Step::kMendThenLower) {
					done = Destructibles::WreckPiece(ref.get(), a_wanted.health, a_wanted.destroyed) && done;
				}
				// Back on, its 3D loaded with what it was just given (the damage stage of its health, a wreck's model).
				const bool back = done && WorkshopDamage::BringsBack(away, a_step, Destructibles::HealthTakesAway(ref.get(), a_wanted.health));
				if (back) {
					ref->Enable(false);
					++copiesBack;
				}
				if (damageLogged < DAMAGE_LOG_MAX) {
					++damageLogged;
					REX::INFO("WorkshopSync: damage: our copy {:08X} of player {}'s {:08X} {} to its builder's (health {}, destroyed {}){}{}", ref->GetFormID(), a_key.first,
						a_key.second, WorkshopDamage::Name(a_step), HealthText(a_wanted), a_wanted.destroyed, done ? "" : ": the copy didn't take it",
						back ? ", and switched back on (our own damage had taken it away)" : away ? " (taken away by our own damage, left off)" : "");
				}
				return done;
			}
		};

		void DamageFrame(Clock::time_point a_now)
		{
			if (a_now >= nextDamageTrack) {
				nextDamageTrack = a_now + WorkshopPower::AUDIT_EVERY;
				TrackOwnDamage();
			}
			SendDamage(a_now);
			if (damageMirrorOn) {
				DamageEngine engine;
				damageMirror.Refresh(engine, a_now);
			}
		}

		// ---- Resources: what pieces count for in a settlement, across games (ResourceMirror.h) ------------

		ResourceMirror::Reporter resources;      // our pieces that count for something
		ResourceMirror::Tally    theirResources;  // what friends' games say theirs count for
		ResourceMirror::Applier  onBenches;       // what of theirs is on our workbenches
		Clock::time_point        nextResourceTrack{};
		Clock::time_point        nextResourceApply{};
		std::uint32_t            mainMenusSeen = 0;      // OpenMenus::MainMenus at the last frame
		std::uint32_t            benchMenusSeen = 0;     // OpenMenus::MainMenus at the last look for our workbenches (SeeMainMenu)
		std::uint32_t            resourcesSent = 0;      // entries sent
		std::uint32_t            resourcesReceived = 0;  // entries received
		std::uint32_t            resourceChanges = 0;    // values changed on our workbenches
		std::uint32_t            resourcesHushed = 0;    // values taken off our workbenches for saves
		std::uint32_t            resourcesLeftover = 0;  // values a loaded save held of an earlier session's, taken off
		std::int64_t             resourcePollUsMax = 0;
		// What each save holds of friends' pieces on our workbenches (nothing, unless its hush failed or never ran): its co-save
		// record, written on the save's thread (ResourceSaveRecord). And what a loaded save's record said, taken off our
		// workbenches once the load is over (OnGameLoaded).
		using BenchValues = std::vector<std::pair<std::uint32_t, ResourceMirror::Values>>;
		std::mutex                 resourceRecordLock;
		ResourceMirror::SaveRecord resourceRecord;   // under resourceRecordLock
		BenchValues                resourcesLoaded;  // under resourceRecordLock

		// What is on our workbenches now, for a save whose hush doesn't run (ResourceMirror::SaveRecord).
		void NoteResourcesOn()
		{
			std::scoped_lock l{ resourceRecordLock };
			resourceRecord.Live(onBenches.On());
		}

		// A piece of ours a friend's game may have a copy of, and whose worth in its settlement it is told: one we built (made
		// at runtime), standing, one of a workbench's workshop items, and no copy (the settlers, workshop items too, count
		// for none of the values sent).
		bool OwnResourcePiece(RE::TESObjectREFR& a_ref)
		{
			return Protocol::IsRuntimeRef(a_ref.GetFormID()) && !a_ref.IsDisabled() && !a_ref.IsDeleted() && !IsCopy(&a_ref) && BenchOf(a_ref);
		}

		// Our pieces that count for anything, from the workshop items of each workbench seen.
		void TrackOwnResources()
		{
			for (const auto benchId : powerBenches) {
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(benchId);
				const auto children = bench && bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				std::vector<std::uint32_t> ids;
				for (const auto& child : children->linkedChildren) {
					const auto ref = child.REFR.get();
					if (ref && child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD && Protocol::IsRuntimeRef(ref->GetFormID()) &&
						!resources.Tracks(ref->GetFormID())) {
						ids.push_back(ref->GetFormID());
					}
				}
				for (const auto id : ids) {
					if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(id) };
						ref && OwnResourcePiece(*ref) && WorkshopResources::CountsForAnything(*ref)) {
						resources.Track(id);
					}
				}
			}
		}

		struct ResourceReporterEngine
		{
			ResourceMirror::Look Look(std::uint32_t a_id)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!ref) {
					return { ResourceMirror::Look::State::kAway, {} };  // its cell unloaded with it: it counts as it did
				}
				if (!OwnResourcePiece(*ref)) {
					return {};  // scrapped, stored, or the ID is another thing's now
				}
				return { ResourceMirror::Look::State::kHere, WorkshopResources::Counts(*ref) };
			}
		};

		void SendResources(Clock::time_point a_now)
		{
			const auto             start = Clock::now();
			ResourceReporterEngine engine;
			const auto             entries = resources.Poll(engine, a_now);
			resourcePollUsMax = (std::max)(resourcePollUsMax, std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
			// The queue's packets go reliably; one the full queue refuses goes again at the next poll (Reporter::Unsent), so a
			// gone piece's one word that it counts for nothing is never lost.
			for (const auto& chunk : ResourceMirror::Chunks(entries)) {
				std::scoped_lock l{ outLock };
				if (outgoing.Push({ Protocol::Encode(Protocol::ResourceStates{ 0, chunk }, Protocol::MessageType::kReportWorkshopResources), 0 })) {
					resourcesSent += static_cast<std::uint32_t>(chunk.size());
				} else {
					resources.Unsent(chunk);
				}
			}
		}

		// Where each friend's piece counts here: the workbench our copy of it was reported at, if we have a copy (none: it
		// isn't placed yet, one of our own pieces stands at its spot, or another friend's copy stands for it).
		struct TallyEngine
		{
			std::uint32_t BenchOf(const ResourceMirror::Key& a_key)
			{
				const auto it = copies.find(a_key);
				if (it == copies.end() || it->second.id == 0) {
					return 0;
				}
				std::scoped_lock l{ copyIdsLock };
				return copyBenches.Of(it->second.id);
			}
		};

		struct BenchEngine
		{
			bool Add(std::uint32_t a_bench, ResourceMirror::Kind a_kind, float a_delta) { return WorkshopResources::AddToBench(a_bench, a_kind, a_delta); }
			std::optional<float> Temporary(std::uint32_t a_bench, ResourceMirror::Kind a_kind) { return WorkshopResources::TemporaryOf(a_bench, a_kind); }
		};

		// The main menu, for what of friends' is on our workbenches (Applier::MainMenu): looked at before anything is put on,
		// taken off for a save or a load, or taken off as the session ends, so none of those works on the world before's
		// workbenches as if they were this world's. One opened and closed since the last look is seen by its count.
		void SeeMainMenu()
		{
			const bool  open = OpenMenus::MainMenuOpen();
			const auto  menus = OpenMenus::MainMenus();
			const bool  since = std::exchange(benchMenusSeen, menus) != menus;
			const auto  benchesBefore = onBenches.On().size();
			BenchEngine benches;
			const auto  off = onBenches.MainMenu(benches, open, since);
			if (benchesBefore > 0 && onBenches.On().empty()) {
				REX::INFO("WorkshopSync: the main menu: friends' pieces' worth on {} workbenches of the world before forgotten; {} values still on them taken off", benchesBefore, off);
				NoteResourcesOn();
			}
		}

		// The host's settlement figures as last heard (WorkshopNumbers.h; a friend's game). Locked: the workshop bar's hooks
		// read them on whatever thread fills the bar.
		std::mutex             numbersLock;
		WorkshopNumbers::Heard numbersHeard;        // under numbersLock
		std::size_t            numbersLeftOut = 0;  // workbenches the last Apply left out of the mirror: the host's figures show there (under numbersLock)

		std::map<std::uint32_t, ResourceMirror::Values> friendsWorth;  // what friends' pieces count for at each workbench, as last applied (FriendsWorth)

		// The artillery of friends' pieces on each workbench, as the Minutemen's "Old Guns" last looked at it.
		std::map<std::uint32_t, float> artillerySeen;

		// Min03Script reads the Castle's artillery only when a workshop event tells it to look (HandleWorkshopEvent), and a
		// number we put on a workbench sends none. So it is told to look when that number has changed and is on.
		void NoteArtillery(const std::map<std::uint32_t, ResourceMirror::Values>& a_totals)
		{
			constexpr std::uint32_t MIN03 = 0x000AA778;  // "Old Guns"
			constexpr std::uint16_t QUEST_RUNNING = 0x0001;
			const auto              guns = [](const std::map<std::uint32_t, ResourceMirror::Values>& a_values, std::uint32_t a_bench) {
				const auto it = a_values.find(a_bench);
				return it != a_values.end() ? it->second[ResourceMirror::kArtillery] : 0.0f;
			};
			std::set<std::uint32_t> benches;
			for (const auto& [bench, values] : a_totals) {
				benches.insert(bench);
			}
			for (const auto& [bench, seen] : artillerySeen) {
				benches.insert(bench);
			}
			bool changed = false;
			for (const auto bench : benches) {
				const auto now = guns(a_totals, bench);
				const auto it = artillerySeen.find(bench);
				if ((it != artillerySeen.end() ? it->second : 0.0f) == now || guns(onBenches.On(), bench) != now) {
					continue;  // as it was, or not on (a save under way)
				}
				artillerySeen[bench] = now;
				changed = true;
			}
			if (!changed) {
				return;
			}
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(MIN03);
			if (quest && (quest->data.flags & QUEST_RUNNING) != 0) {
				const bool asked = Papyrus::CallMethod(quest, "Min03Script", "HandleWorkshopEvent", false);
				REX::INFO("WorkshopSync: friends' artillery on our workbenches changed: Old Guns {}", asked ? "looks at it again" : "could not be asked to look again");
			}
		}

		void PutResourcesOn(Clock::time_point a_now)
		{
			nextResourceApply = a_now + ResourceMirror::APPLY_EVERY;
			SeeMainMenu();
			TallyEngine tally;
			BenchEngine benches;
			// A settlement whose figures the host's game tells is the host's: no worth of copies goes on our workbench there, and
			// what was on it comes off (WorkshopNumbers::WithoutHosts).
			auto totals = theirResources.Totals(tally);
			{
				std::scoped_lock n{ numbersLock };
				numbersLeftOut = WorkshopNumbers::WithoutHosts(totals, numbersHeard);
			}
			friendsWorth = totals;
			if (const auto changed = onBenches.Apply(benches, totals, a_now); changed > 0) {
				resourceChanges += static_cast<std::uint32_t>(changed);
				NoteResourcesOn();
			}
			NoteArtillery(totals);
		}

		// Our world is gone: what our tracked pieces counted for at friends' is sent as nothing, and those of the next world
		// are found again (Reporter::WorldGone).
		void ForgetOwnPieces(std::string_view a_why)
		{
			if (const auto gone = resources.WorldGone(); gone > 0) {
				REX::INFO("WorkshopSync: {}: {} of our pieces counting in friends' settlements were the world before's; sent as counting for nothing", a_why, gone);
			}
		}

		void ResourceFrame(Clock::time_point a_now)
		{
			// The main menu: the world played until it opened is gone, whatever comes next, and a coc from it sends no message
			// (no load, no new game). While it is open, no piece of ours is looked for (the old world's may still be in memory);
			// one opened and closed between two frames is seen by its count.
			const bool atMainMenu = OpenMenus::MainMenuOpen();
			if (const auto menus = OpenMenus::MainMenus(); atMainMenu || menus != mainMenusSeen) {
				mainMenusSeen = menus;
				ForgetOwnPieces("the main menu");
			}
			if (!atMainMenu && a_now >= nextResourceTrack) {
				nextResourceTrack = a_now + WorkshopPower::AUDIT_EVERY;
				TrackOwnResources();
			}
			SendResources(a_now);
			if (a_now >= nextResourceApply) {
				PutResourcesOn(a_now);
			}
		}

		// The new world's clear of what we put on the old one's workbenches (Applier::ForgetWorld), and what a loaded save's
		// record says it held taken off (OnGameLoaded says which, and why).
		void ClearResourcesForNewWorld(bool a_newGame)
		{
			artillerySeen.clear();
			BenchEngine benches;
			const auto  unreached = onBenches.On().size();
			if (const auto off = onBenches.ForgetWorld(benches, a_newGame); off > 0) {
				REX::WARN("WorkshopSync: the new game's workbenches still held {} values of friends' pieces; taken off", off);
			} else if (!a_newGame && unreached > 0) {
				REX::WARN("WorkshopSync: {} workbenches of the world before couldn't be reached before the load; forgotten", unreached);
			}
			BenchValues leftover;
			{
				std::scoped_lock l{ resourceRecordLock };
				leftover.swap(resourcesLoaded);
			}
			if (a_newGame) {
				leftover.clear();  // a new game has no save: a record read for an earlier load is no record of its
			}
			if (const auto off = ResourceMirror::TakeOffRecord(benches, leftover); !leftover.empty()) {
				resourcesLeftover += static_cast<std::uint32_t>(off);
				REX::WARN("WorkshopSync: the save held friends' pieces' worth on {} workbenches; {} values taken off (only what each still holds)", leftover.size(), off);
			}
			NoteResourcesOn();
		}

		// Friends' pieces off our workbenches (the session ended).
		void TakeResourcesOff(std::string_view a_why)
		{
			SeeMainMenu();  // a session ended at the main menu: only what the workbenches still hold comes off
			BenchEngine benches;
			if (const auto off = onBenches.TakeAllOff(benches); off > 0) {
				REX::INFO("WorkshopSync: {}: {} values of friends' pieces taken off our workbenches", a_why, off);
			}
			NoteResourcesOn();
		}

		MachineShare::AnimMirror animMirror;  // friends' machines' animation events, given to their copies (MachineFrame)

		void ForgetRackGear(const Key& a_key);  // with the armor racks, below

		void ApplyNow(const Key& a_key, const Protocol::WorkshopItem& a_item)
		{
			if (HoldBack(a_key, a_item)) {
				return;  // the engine holds that copy for our player: applied once it is let go (SharedFrame)
			}
			if (a_item.op == Protocol::WorkshopOp::kScrapped) {
				ForgetStatesOf(a_key);
				ForgetRackGear(a_key);
				if (const auto it = copies.find(a_key); it != copies.end()) {
					graphsTold.Forget(it->second.id);
				}
			}
			EngineWorld world;
			WorkshopApply::Apply(world, copies, twins, inbox, counts, a_key, a_item);
		}
	}

	namespace
	{
		// The engine addresses above (1.11.240's; old-gen has the wire one only so far): the workshop's sharing is off on
		// a runtime without all of them, said once in the log.
		bool Available()
		{
			static const Runtime::Feature feature{ "WorkshopSync", { CAN_SCRAP_REF, BLOCK_INTERACTION_KEYWORD, REMOVE_GRID_ITEM, DISCONNECT_SPLINE, IS_POWERED,
																ITEM_GENERATES_POWER, SWITCH_LIGHT, BUILD_AREA_KEYWORD } };
			return feature.On();
		}
	}

	bool WorkshopModeScraps(RE::TESObjectREFR& a_ref)
	{
		if (!Available()) {
			return false;
		}
		return CanScrap(a_ref);
	}

	RE::TESObjectREFR* WorkbenchOf(const RE::TESObjectREFR& a_ref)
	{
		return BenchOf(a_ref);
	}

	bool IsWorkbenchAnchor(const RE::TESObjectREFR* a_ref)
	{
		if (!a_ref || a_ref->As<RE::Actor>()) {
			return false;
		}
		if (a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kWorkshop)) {
			return true;
		}
		// A workbench of the game's files never visited in this save may not have its workshop data yet.
		const auto base = a_ref->GetObjectReference();
		const auto keywords = base ? base->As<RE::BGSKeywordForm>() : nullptr;
		return keywords && keywords->HasKeywordID(WORKSHOP_KEYWORD);
	}

	namespace
	{
		// The crafting menus' gather of what their recipes may use, and the settlement lookup it calls (CraftingWorkshop.h).
		constexpr REL::ID     WORKBENCH_GATHER{ 2224943 };  // (+B28540)
		constexpr REL::ID     GET_WORKSHOP{ 2194973 };      // Workshop::GetWorkshop(TESObjectREFR&) (+385A80)
		constexpr std::size_t CALL_STUB = 14;               // what a write_call<5> takes of the trampoline

		using GetWorkshopFn = RE::TESObjectREFR* (*)(RE::TESObjectREFR&);
		GetWorkshopFn              originalGetWorkshop = nullptr;
		std::atomic<std::uint32_t> craftingAtCopies{ 0 };   // gathers at a copy of a friend's station, read from our workbench
		std::atomic<std::uint32_t> craftingUnbenched{ 0 };  // ... at one whose workbench is no workbench here: the player's alone
		constexpr std::uint32_t    MAX_CRAFTING_LOGGED = 20;

		// The gather asks which settlement the menu's workbench reads. The engine's answer (the station's link) stands; a
		// station with none that is our copy of a friend's piece reads the workbench their report named, as theirs does in
		// their game. On the menu's thread: the copies' workbenches are read under their lock, and the log is the main
		// thread's.
		RE::TESObjectREFR* CraftingWorkshopHook(RE::TESObjectREFR& a_workbench)
		{
			const auto linked = originalGetWorkshop(a_workbench);
			if (linked) {
				return linked;
			}
			const auto    station = a_workbench.GetFormID();
			std::uint32_t named = 0;
			if (IsCopy(&a_workbench)) {
				std::scoped_lock l{ copyIdsLock };
				named = copyBenches.Of(station);
			}
			if (named == 0) {
				return nullptr;  // a station of the world's or ours with no settlement: vanilla reads the player's things alone
			}
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(named);
			if (CraftingWorkshop::Pick(0, named, IsWorkbenchAnchor(bench)) == 0) {
				if (craftingUnbenched.fetch_add(1) < MAX_CRAFTING_LOGGED) {
					MainThread::Post([station, named] {
						REX::WARN("WorkshopSync: crafting at {:08X}, our copy of a friend's station, reads only our player's things: its workbench {:08X} is no workbench here",
							station, named);
					});
				}
				return nullptr;
			}
			if (craftingAtCopies.fetch_add(1) < MAX_CRAFTING_LOGGED) {
				MainThread::Post([station, named] {
					REX::INFO("WorkshopSync: crafting at {:08X}, our copy of a friend's station, reads workbench {:08X}'s junk and supply lines, as a station of ours would",
						station, named);
				});
			}
			return bench;
		}

		// TESObjectLIGH's light maker (+454880 in 1.11.240): makes a light reference's light (its ExtraLight), called by the
		// light's 3D load and by SwitchLight's task (+500260) when a light is switched on. For a base flagged to wait for power
		// (OBJ_LIGH flag 0x20: the light bulb 000560DF has 0x21) or a reference flagged so, it first asks Workshop::IsPowered
		// (2194916) and makes no light if that says no: a workshop item off our power grids (a bench link, a powered grid)
		// isn't powered, and our copy of a friend's bulb is on none. So the bulb's graph took "Powered" and its mesh glowed,
		// but it never had a light (the rig: no ExtraLight on the copy, which the builder's powered bulb has).
		constexpr REL::ID     GENERATE_LIGHT{ 2198256 };
		constexpr std::size_t GENERATE_LIGHT_IS_POWERED_CALL = 0x1A9;  // E8 to Workshop::IsPowered (+382530)

		using IsPoweredFn = bool (*)(RE::TESObjectREFR&);
		IsPoweredFn                originalLightPowered = nullptr;
		std::atomic<std::uint32_t> copyLightsMade{ 0 };  // lights made for copies shown powered

		// The light maker's power check: the game's answer, or, for one of our copies shown powered (litCopies), yes. On the
		// thread that makes the light (the main thread or a loader's): the copies are read under their lock.
		bool LightPoweredHook(RE::TESObjectREFR& a_ref)
		{
			if (originalLightPowered(a_ref) || HostPowers(a_ref.GetFormID())) {
				return true;
			}
			{
				std::scoped_lock l{ litLock };
				if (!litCopies.contains(a_ref.GetFormID())) {
					return false;
				}
			}
			if (!IsCopy(&a_ref)) {
				return false;  // a lost copy's ID, another light's now
			}
			copyLightsMade.fetch_add(1);
			return true;
		}
	}

	namespace
	{
		// The engine's test of whether a workshop piece can produce now (+3868C0 in 1.11.240), which Papyrus'
		// CanProduceForWorkshop and the workbench's recount go by, asks Workshop::IsPowered of a piece that needs power. The
		// Castle's radio (MinutemenCentralScript.UpdateRadioStationStatus) goes by it alone.
		constexpr REL::ID     CAN_PRODUCE{ 2194986 };
		constexpr std::size_t CAN_PRODUCE_IS_POWERED_CALL = 0xBC;  // E8 to Workshop::IsPowered (+382530)

		IsPoweredFn originalProducePowered = nullptr;

		// The game's answer, or yes for a piece the plugins placed at the host's settlement that the host's game powers
		// (WorkshopPower::Placed). Any thread.
		bool ProducePoweredHook(RE::TESObjectREFR& a_ref)
		{
			return originalProducePowered(a_ref) || HostPowers(a_ref.GetFormID());
		}
	}

	namespace
	{
		// ---- The shared workshop (SharedWorkshop.h) ------------------------------------------------------
		//
		// At a settlement the host owns, a friend's build or wire is a numbered request the host's game performs on its own
		// pieces (docs/DESIGN.md "Shared workshop"). The friend's side: its placed event becomes a request, and the answer
		// adopts its piece as a copy of the host's (Adopt) or leaves it the friend's own; a wire it strung between two copies
		// is taken off in the same frame (DetachWire) and asked of the host. The host's side: the request is checked, the
		// piece made where the friend's stood and finished with the engine's own placement steps (FinishEngine), then
		// answered. The hooks (InstallPicks) let workshop mode pick a copy to wire it, refuse to grab it, and turn its Scrap and
		// its Store into requests of the host (when the host's bSharedWorkshopEdit allows them; refused with a notice if not).
		//
		// The game's own functions (1.11.240), by their PDB names:

		// The two picks of Workshop::UpdateForegroundReferenceJob that ask Workshop::IsInteractionBlocked (2195179: the
		// reference has WorkshopBlockInteractionKeyword) at +0x4FA (a 5-byte call, the reference in rcx): the general pick
		// (+3ABF60; what E, Store, Scrap and the wire's first end act on) and the wire pick (+3AB130; the wire's second end).
		// The third, the snap magnet (2195313), is left as it is: a copy is never snapped to.
		constexpr REL::ID     PICK_GENERAL{ 2195314 };
		constexpr REL::ID     PICK_WIRE{ 2195312 };
		constexpr REL::ID     IS_INTERACTION_BLOCKED{ 2195179 };
		constexpr std::size_t PICK_BLOCKED_CALL = 0x4FA;
		// Workshop::CanStoreRef(TESObjectREFR&) (+39F0A0), asked by Workshop::CanStorePlacementItem (+384BD0, which the menu's
		// button hints ask every frame, and the Cancel key once) at +0x80 and by Workshop::RequestStorePlacementItem (+3853F0) at
		// +0x8E. Both refuse a copy silently: the key's refusal is counted and said where the menu asks (MENU_STORE_CALL).
		constexpr REL::ID     CAN_STORE_PLACEMENT_ITEM{ 2194963 };
		constexpr REL::ID     REQUEST_STORE_PLACEMENT_ITEM{ 4477212 };
		constexpr REL::ID     CAN_STORE_REF{ 2195195 };
		constexpr std::size_t CAN_STORE_CALL = 0x80;
		constexpr std::size_t REQUEST_STORE_CALL = 0x8E;
		// Workshop::WorkshopCanScrapRef(TESObjectREFR&, bool) (CAN_SCRAP_REF above), asked by Workshop::CanScrapPlacementRef(bool)
		// (+39E830, the Scrap button: the hints ask it every frame) at +0x188, refused silently, and by
		// Workshop::RequestScrapPlacementItem (+385310; only the menu's XButton calls it) at +0x85, refused, counted and said.
		// Its other callers (the general filter, the navmesh) are left alone: a copy must pass the general filter.
		constexpr REL::ID     CAN_SCRAP_PLACEMENT_REF{ 2195192 };
		constexpr REL::ID     REQUEST_SCRAP_PLACEMENT_ITEM{ 2194966 };
		constexpr std::size_t CAN_SCRAP_CALL = 0x188;
		constexpr std::size_t REQUEST_SCRAP_CALL = 0x85;
		// The engine's scrap confirmation (ExamineConfirmMenu, opened by Workshop::RequestScrapRef with the rewards worked out
		// from the piece's recipe) runs Workshop::RequestScrapCallback::OnAccept (+3C19C0) on Yes, which calls
		// Workshop::ScrapReference(ContextData&, NiPointer<TESObjectREFR>&, BSTArray<BSTTuple<TESBoundObject*, uint>>* rewards)
		// (+393F30) at +0x107 (a 5-byte call). For a copy of the host's piece that call becomes a request of the host
		// (ScrapAcceptHook); the rest of OnAccept (the menu's "ItemScrapped", the sound, back to the selected recipe) runs as the
		// engine wrote it, harmless. The host's own game scraps for a friend with the same function, a null rewards pointer
		// (the engine then works the yield out itself; an empty array would give nothing), inside the bench and budget scopes.
		constexpr REL::ID     SCRAP_ACCEPT{ 2195603 };
		constexpr REL::ID     SCRAP_REFERENCE{ 2195125 };
		constexpr std::size_t SCRAP_ACCEPT_CALL = 0x107;
		// The engine's store confirmation (a plain yes/no message box, MessageMenuManager::CreateYesNoMessage, opened by
		// Workshop::RequestStorePlacementItem once CanStoreRef passed the piece) runs Workshop::RequestStoreCallback's Run (+3B8180,
		// the callback's vtable[1], the button in dl: only 0, Yes, goes on) which calls Workshop::DestroyItem(ContextData&,
		// NiPointer<TESObjectREFR>&, bool store, bool onlyDisconnect, bool quiet) (+393220) at +0xDE (a 5-byte call: rcx the
		// callback's ContextData copy at +0x18, rdx a local NiPointer of the piece, r8b 1, r9d 0, [rsp+20h] 0; nothing of rax read
		// after). For a copy of the host's piece that call becomes a request of the host (StoreAcceptHook); the rest of Run (the
		// placement handle cleared, back to the selected recipe) runs as the engine wrote it, harmless. The host's own game stores
		// for a friend with the same function (store, not only disconnecting, quiet) inside the bench and budget scopes.
		constexpr REL::ID     STORE_ACCEPT{ 2195501 };
		constexpr REL::ID     DESTROY_ITEM{ 2195122 };
		constexpr std::size_t STORE_ACCEPT_CALL = 0xDE;
		// Workshop::FindAndRemoveHolotapeFromTerminal(TESObjectREFR&) (+39E560), void: nothing unless the reference's base is a
		// terminal; then the holotape it holds (the first item of its inventory list, else a holotape in its base's container)
		// goes to the player (TESObjectREFR::AddInventoryItem on g_PlayerCharacter, one of it). The store callback's Run calls
		// it on the piece (rcx the raw reference) just before its DestroyItem call, and Workshop::ScrapReference calls it
		// itself: so the host's store for a friend calls it first too (StorePiece), or the tape would go with the terminal.
		constexpr REL::ID FIND_AND_REMOVE_HOLOTAPE{ 2195190 };
		// Workshop::ExtraData::UseDeletedItem(TESObjectREFR&) (+388950): takes one of the reference's base off the workbench's stored
		// list (the entry removed at 0), as placing a piece from the store does; true when it found one. The dev stand-in for
		// placing a stored piece back (wsstored <bench> use <ref>), nothing else.
		constexpr REL::ID USE_DELETED_ITEM{ 2195009 };
		// The grab. Workshop::SetSelectedEditItem (2195119) is not it: the general pick calls it every frame for whatever the
		// crosshair is on (the highlight; workshop mode's placement item, PLACEMENT_ITEM, is that piece at idle), and a copy must
		// be highlighted to be wired. The menu's user event handler (+B2C170) grabs on Accept: with no new piece and nothing held,
		// it asks Workshop::WorkshopCanSelectRef(TESObjectREFR&) (+384880; a hash list of bases the player may never move,
		// which a copy passes) of the highlighted piece at +0x148D, and only then repairs it (RequestRepairItem) or picks it up
		// (UpdateActiveEdit, the ItemGrabbedEvent). Refused there, counted and said. Workshop::CanSelectPlacementRef (+384CD0, the
		// Move button's hint, every frame) asks it at +0x80: refused silently.
		constexpr REL::ID     WORKSHOP_MENU_EVENT{ 2224981 };
		constexpr REL::ID     WORKSHOP_CAN_SELECT_REF{ 2194958 };
		constexpr REL::ID     CAN_SELECT_PLACEMENT_REF{ 2194964 };
		constexpr std::size_t MENU_SELECT_CALL = 0x148D;
		constexpr std::size_t CAN_SELECT_CALL = 0x80;
		// The menu's Cancel with nothing held and not placing a new piece asks Workshop::CanStorePlacementItem() at +0xA5B, and
		// stores the highlighted piece when it may (else workshop mode's own Cancel): the Store key's one call, where its
		// refusal of a copy is counted and said.
		constexpr std::size_t MENU_STORE_CALL = 0xA5B;
		// The general pick, read whole (1.11.240): Workshop::UpdateForegroundReferenceJob (2194909, +3820F0), run each frame by a
		// job (JobListManager, +BD5980) with a Workshop::ContextData made from the player (+3897F0: the ray is the player's
		// GetEyeVector(origin, direction, false), not the camera), calls it at +0x46 while no new piece is being placed and none
		// is held. It casts a 0.1-unit shape 600 units along that ray through the cell's havok world (hknpWorld::castShape, every
		// layer but the actor zone and the navcut), sorts the hits near to far (the collector's sort, 2256236, at +0x3ED), and
		// for each: a trigger body is skipped; one with no reference (TESHavokUtilities::FindBodyIdRef, 2208693, at +0x469) that
		// is static or terrain ends the search; the player (the PlayerCharacter singleton, by address), a marker or a primitive
		// is skipped; a door is taken as its linked reference; then the pick test (IsInteractionBlocked, +0x4FA, hooked above)
		// and the general filter (2195585, +3BF6F0, at +0x511: a workshop item, or one the player could scrap, build, store or
		// carry, inside the open workbench's build area, never a used furniture marker). The first reference to reach the test
		// ends the search: highlighted (+3B7D30, Workshop::SetSelectedEditItem's caller) if it passes both, nothing highlighted
		// if either refuses it (the "general" flag, r13b, sets the stop at +0x5CD). So whatever stands in front, refused, hides
		// what is behind it. A friend's stand-in is no player to the engine: standing between the eye and a piece (or on the
		// player's own spot, where the cast starts inside it) it was refused by the filter and ended every search (the rig's
		// run at 98d80fd3: "00000014:skipped 00000014:skipped body3413:no-ref FF00103A:filter-no", FF00103A the host's
		// stand-in, whichever way the VM looked). The hits' call names a stand-in the player, so the engine passes it by as it
		// passes the player, in the general pick and the wire pick (2195312, the same loop: its FindBodyIdRef call is at +0x469
		// too). The filter's own call admits a copy the test admitted (a copy is no workshop item of ours, and the filter's other
		// tests were never written for one), when the copy belongs to the open workbench (the filter's build-area test, kept).
		constexpr REL::ID     FOREGROUND_JOB{ 2194909 };
		constexpr std::size_t FOREGROUND_PICK_CALL = 0x46;
		constexpr REL::ID     FIND_BODY_REF{ 2208693 };
		constexpr std::size_t PICK_HIT_CALL = 0x469;
		constexpr REL::ID     GENERAL_FILTER{ 2195585 };
		constexpr std::size_t PICK_FILTER_CALL = 0x511;
		// The wire pick's run (1.11.240): the job calls it at +0xCC (the same lambda and context, the flag 0) every frame the
		// placement item is a wire (TESObjectREFR::IsSpline): one held, and also one only highlighted at idle, when the general
		// pick has run first in the same frame (the job runs the general pick only with nothing selected or its byte 430f6ee8
		// 0, at idle; a held wire runs the wire pick alone). Its loop is the general pick's, with its own filter at +0x511:
		// Workshop's wire filter (2195584, +3BF4B0) passes a reference with the workshopPowerConnection actor value or the
		// power keyword (4797192, read below; both the base's, so a copy of a piece that has one has it too), passes the
		// wire's first end, and refuses a reference the bench's grids already connect to the first end. A piece with neither
		// (a light bulb, 000560DF) is no wire end in any game: the filter refuses it, copy or not.
		// It asks nothing of owners, workbenches or the build area. What it passes is the wire's target (SetWireTarget,
		// 2195498, at +0x5C1: its handle in WIRE_TARGET), and the placement update's spline status (2195059) says whether the
		// wire may go there: CAN_PLACE below is that status (SharedWorkshop::WireStatusName). Watched only: a copy needs nothing
		// at the wire filter that the pick test (hooked above) doesn't already give it.
		constexpr std::size_t FOREGROUND_WIRE_CALL = 0xCC;
		constexpr REL::ID     WIRE_FILTER{ 2195584 };
		constexpr REL::ID     WIRE_FIRST_END{ 4797240 };  // an ObjectRefHandle: the end the wire was started at
		constexpr REL::ID     WIRE_TARGET{ 4797239 };     // an ObjectRefHandle: the second end the wire pick found (none: 0)
		constexpr REL::ID     POWER_KEYWORD{ 4797192 };   // a BGSKeyword*: the wire filter's other way to pass
		// Workshop::RequestScrapPlacementItem asks its scrap test only while this byte is 0 (1.11.240: the placement job,
		// 2195216, sets it to 1 when the menu's Accept on a new piece asks it to, 2195215; the placement, 2195151, 2195152 and
		// PlaceCurrentReference put it back to 0). A 1 left there turns every Scrap key away before the test, silently.
		constexpr REL::ID SCRAP_GATE{ 4797148 };
		// The keyword WorkshopCanScrapRef refuses a reference for. Short of it, for a reference that is no actor and no
		// inventory item (a wire), the test reads only its base: inGameFormFlags bit 0, or a MISC with components.
		constexpr REL::ID SCRAP_BLOCK_KEYWORD{ 4797212 };
		// TESContainer::ContainerCanHoldForm(TESBoundObject*) (+30E570): WorkshopCanScrapRef's "a thing one carries" test.
		constexpr REL::ID CONTAINER_CAN_HOLD_FORM{ 2193008 };
		// The cast's hits, read for the pick watch once sorted: the collector (hknpAllHitsCollector) holds them at +0x20 and
		// their count at +0x28; each is a hknpCollisionResult of 0x60 bytes: the hit's position in havok units at +0x00, the
		// fraction of the cast at +0x20, the body id at +0x40 and its shape's collision filter info at +0x4C (the layer in its
		// low seven bits), as the pick's loop reads them.
		constexpr REL::ID     PICK_SORT{ 2256236 };
		constexpr std::size_t PICK_SORT_CALL = 0x3ED;
		constexpr std::size_t CAST_HITS = 0x20;
		constexpr std::size_t CAST_COUNT = 0x28;
		constexpr std::size_t CAST_STRIDE = 0x60;
		constexpr std::size_t CAST_FRACTION = 0x20;
		constexpr float       CAST_REACH = 600.0f;  // the cast's length (the constant at +2483E54): a fraction of it is a distance
		constexpr std::size_t CAST_BODY = 0x40;
		constexpr std::size_t CAST_FILTER = 0x4C;

		// The engine's own finish of a placed piece (SharedWorkshop::FINISH_STEPS), each a plain function:
		constexpr REL::ID SET_IS_WORKSHOP_ITEM{ 2194972 };     // Workshop::SetIsWorkshopItem(TESObjectREFR&, bool, TESObjectREFR* bench)
		constexpr REL::ID BUDGET_ADD_OBJECT{ 2195107 };        // Workshop::Budget::AddObject(TESObjectREFR&)
		constexpr REL::ID BUDGET_REMOVE_OBJECT{ 2195108 };     // Workshop::Budget::RemoveObject(TESObjectREFR&) (an adopted piece off our budget)
		// The budget's running totals are workshop mode's globals, loaded from a workbench's actor values when workshop mode
		// is entered there (Workshop::Budget::Initialize(TESObjectREFR& bench), 2195106, +390330: the maximum triangles and draws
		// into 4797248 and 4797252, the current ones into 4797162 and 4797163, each a 32-bit integer; read in 1.11.240). AddObject
		// and RemoveObject add to the current totals and, with the current workbench set, write them to that workbench. So
		// outside workshop mode at the bench the totals are loaded first and put back after (BudgetScope), or a stale figure
		// (another settlement's, or 0 after a load) would be written onto the bench, into the host's save.
		constexpr REL::ID BUDGET_INITIALIZE{ 2195106 };
		constexpr REL::ID BUDGET_TRIANGLES{ 4797162 };
		constexpr REL::ID BUDGET_DRAWS{ 4797163 };
		constexpr REL::ID BUDGET_MAX_TRIANGLES{ 4797248 };
		constexpr REL::ID BUDGET_MAX_DRAWS{ 4797252 };
		constexpr REL::ID BUDGET_SPENT{ 2194881 };  // float() (+37D6C0): the fuller of the two totals, 1 at most; workshop mode's menu builds nothing at 1
		constexpr REL::ID MAKE_REFERENCE_STATIC{ 2195055 };    // Workshop::MakeReferenceStatic(TESObjectREFR&)
		constexpr REL::ID SET_FURNITURE_USED{ 2195158 };       // Workshop::SetFurnitureUsed(TESObjectREFR&, bool)
		constexpr REL::ID CHECK_SNAPPED_POWER{ 2195213 };      // Workshop::CheckSnappedPowerConnections(ContextData&, TESObjectREFR&, PlacementItemData&)
		constexpr REL::ID PLACEMENT_DATA_CLEAR{ 2195555 };     // Workshop::PlacementItemData::Clear()
		constexpr REL::ID EXTRA_ADD_ITEM{ 2194996 };           // Workshop::ExtraData::AddItem(TESObjectREFR&)
		constexpr REL::ID ESTABLISH_TERMINAL_LINKS{ 2195102 }; // TerminalUtils::EstablishTerminalLinks(TESObjectREFR&)
		constexpr REL::ID UPDATE_DYNAMIC_NAVMESH{ 2201206 };   // TESObjectREFR::UpdateDynamicNavmesh(bool)
		constexpr REL::ID CALCULATE_POWER_RATING{ 2194985 };   // Workshop::CalculatePowerRating(TESObjectREFR& bench)
		constexpr REL::ID RECALCULATE_RESOURCES{ 2194984 };    // Workshop::RecalculateResources(TESObjectREFR& bench)
		constexpr REL::ID COUNT_LINKED{ 2195260 };             // +3A71D0: its count of the workbench's linked references (PutAwayCount.h)
		constexpr REL::ID COUNTS_FOR_BENCH{ 2194917 };         // +382610: char(TESObjectREFR*), asked of each once; not 0: it counts
		constexpr REL::ID ADD_RESOURCE{ 2195481 };             // +3B5670: (a reference's and the workbench's addresses, a value); 0: no more
		// Workshop::Repair(TESObjectREFR&): what workshop mode's Repair runs once the cost is paid (1.11.240, read statically):
		// BGSDestructibleObjectForm::ClearDestruction and the destroyed flag cleared, the piece's ItemRepairedEvent, its "Reset"
		// animation event, PowerUtils::SetInitialState, and the recount of the workbench the piece is linked to, queued. It
		// reads the workbench off the piece, not off workshop mode: it has a caller outside the menu too.
		constexpr REL::ID WORKSHOP_REPAIR{ 2194899 };
		// Workshop::GetRecipe(TESObjectREFR*): the constructible object that builds a reference's base, from the engine's map
		// of them by created form; null if nothing builds it. What the Repair key's cost is read from. The map is filled by
		// Workshop::InitItemRecipeMaps from every recipe the data holds, at the game data load (MainStatus stage 2, sent by the
		// data load thread) and at each game reset, not by workshop mode (1.11.240, read statically).
		constexpr REL::ID WORKSHOP_GET_RECIPE{ 2194980 };
		constexpr REL::ID PLACED_EVENT_SOURCE{ 2195289 };      // Workshop::QSource<Workshop::ItemPlacedEvent>()
		constexpr REL::ID ADD_CONNECTION{ 2194998 };           // Workshop::ExtraData::AddConnection(TESObjectREFR&, TESObjectREFR&, TESObjectREFR* wire)
		// The workshop's wire shaping (+38DB50, ID 2195071; 1.11.240, read statically): (context, wire, end A, its connect node,
		// end B, its connect node). Each end's point is read from its WorkshopConnectPoints node (+38D4F0; the reference's own
		// place while it has no 3D), the wire is put at their midpoint (SetLocationOnReference), its spline set from the half
		// vector with a thickness from its length (SetBendableSplineInfo +2915A0), its 3D rebuild queued; then, with a context,
		// a check against workshop mode's placement (+38C8A0), skipped with none, and the length check (+38CED0, which also
		// writes workshop mode's wire status byte, written again by its own update each frame). Workshop::PlaceCurrentReference
		// calls it for a placed wire (+399465), and through +38DD30 for the wires of a moved piece (+39BD07).
		constexpr REL::ID SHAPE_WIRE{ 2195071 };
		// PowerUtils::UpdateMovingWirelessItem(TESObjectREFR&, Workshop::ExtraData&) (1.11.240, read statically): on a radiator
		// (the PowerRadiation value), GatherPotentialConnectionsAroundRadiator, and ConnectToRadiator for each receiver in its
		// range it doesn't reach yet; then, only on a receiver (ItemIsPowerReceiver), its wireless link read again (RemoveConnection,
		// UpdateWirelessConnection, PowerOff/PowerOn, SwitchLight). Run only on radiator ends that aren't receivers
		// (SharedWorkshop::GathersReceivers): the receiver half unpowers a wired light outside workshop mode.
		constexpr REL::ID UPDATE_MOVING_WIRELESS{ 2195088 };
		// Workshop mode's current workbench (an ObjectRefHandle; null outside workshop mode): the budget, MakeReferenceStatic and
		// the snapped-power check read it. Set to the piece's workbench for the finish, and put back after (BenchScope).
		constexpr REL::ID CURRENT_WORKSHOP{ 4797241 };
		// Workshop mode's "new item mode" byte (+2EDEF38; Workshop::QNewItemMode is "byte == 0"): 0 only while a new piece is
		// being placed, 1 otherwise, at idle and after a load too (the rig read it so). MakeReferenceStatic reads it twice
		// (+0x133, +0x162): with 0 the piece gets InitScripts, the loaded event and its power's initial state (a new piece);
		// with 1 it is put back as a moved one. So the finish sets it to 0 for its steps and puts it back (NewItemScope); it
		// says nothing about what the host holds.
		constexpr REL::ID MOVING_ITEM{ 2661518 };
		// Workshop mode's placement item (an ObjectRefHandle; Workshop::SetSelectedEditItem's): the new piece's ghost while one is
		// placed, the grabbed piece while one is held, and otherwise the piece merely highlighted under the crosshair. Held in
		// the player's hands only with the active-edit byte set (Workshop::HasActiveEditItem: the handle and +30F6EE8 != 0);
		// Workshop::CanPlaceItem is the handle and +30F6EE7 == 1 (the ghost green; while a wire is held, the update copies the
		// spline status there, whose other values say why not). A pending piece of ours held is not adopted until it is put down.
		constexpr REL::ID PLACEMENT_ITEM{ 4797235 };
		constexpr REL::ID ACTIVE_EDIT{ 4797147 };
		constexpr REL::ID CAN_PLACE{ 4797146 };
		// Workshop::SetSelectedEditItem(const ObjectRefHandle&) (+392D60): the highlight, as the general pick sets it each frame. It
		// does nothing for the piece highlighted already. For another it takes the old outline off (+378DE0, 2194804), and keeps
		// the new piece's place and angles (+30F76C0, +30F76D0) and its 3D, which the outline holds a reference to. The grab never
		// reads the place again. A cancelled grab (+397420, 2195151) puts the piece back at the place it had when it
		// was highlighted, and a drop (+397780, 2195152) tells by it whether the piece moved. A null handle is the pick's own call
		// for nothing under the crosshair.
		constexpr REL::ID SET_SELECTED_EDIT_ITEM{ 2195119 };
		// Workshop::QSource<Workshop::ItemDestroyedEvent>(): what the game's scrap notifies, which Papyrus answers by undoing
		// what it did for the piece (a settler's assignment to a bed or a crop, the workshop's counts); an adopted piece gets
		// it, so our save keeps no assignment to a reference that is the host's now.
		constexpr REL::ID DESTROYED_EVENT_SOURCE{ 2195286 };
		// Workshop::QSource<Workshop::ItemMovedEvent>(): what the engine's drop of a moved piece notifies (Workshop::
		// UpdateActiveEdit, 2195152 +0x1198; RegisterForItemMoved, 2194932 +0x9, registers with it), which Papyrus answers with
		// OnWorkshopObjectMoved and our own MovedSink with the piece's report. A move made for a friend notifies it.
		constexpr REL::ID MOVED_EVENT_SOURCE{ 2195288 };
		// The keyword (a BGSKeyword*) a piece stacked on another is linked to it with: the engine's drop reads the moved
		// piece's linked children under it (those standing on it follow, or are unlinked and scrapped) and clears the moved
		// piece's own link. A piece with such children is never moved for a friend, and the moved piece's own link is cleared.
		constexpr REL::ID STACK_KEYWORD{ 4797181 };
		// Workshop::ItemNeedsRepair(TESObjectREFR*): what the menu's Accept asks of the highlighted piece after its select test
		// (2224981): yes leads to the engine's repair, no to the grab. A leaf reader. A damaged copy is never let through
		// to either by the grab key (SharedMove::OnGrabKey).
		constexpr REL::ID ITEM_NEEDS_REPAIR{ 2195056 };
		// The workshop's power wire (what the wire tool strings).
		constexpr std::uint32_t WIRE_BASE = 0x0001D971;

		using IsBlockedFn = bool (*)(RE::TESObjectREFR&);
		using CanStoreFn = bool (*)(RE::TESObjectREFR&);
		using CanScrapFn = bool (*)(RE::TESObjectREFR&, bool);
		using CanSelectFn = bool (*)(RE::TESObjectREFR&);
		using CanStoreItemFn = bool (*)();
		using ScrapFn = void (*)(RE::Workshop::ContextData&, RE::NiPointer<RE::TESObjectREFR>&, RE::BSTArray<RE::BSTTuple<RE::TESBoundObject*, std::uint32_t>>*);
		using DestroyFn = void (*)(RE::Workshop::ContextData&, RE::NiPointer<RE::TESObjectREFR>&, bool, bool, bool);  // store, only disconnect, quiet
		using UseDeletedFn = bool (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&);
		using GeneralPickFn = void (*)(void*, RE::Workshop::ContextData&, bool);  // the pick's lambda, the context, "general"
		using FindBodyRefFn = RE::TESObjectREFR* (*)(void*, std::uint32_t);      // hknpBSWorld&, hknpBodyId (four bytes, by value)
		using GeneralFilterFn = bool (*)(void*, RE::TESObjectREFR&);
		using PickSortFn = void (*)(void*);                                       // the cast's collector
		IsBlockedFn     originalIsBlocked = nullptr;
		CanStoreFn      originalCanStore = nullptr;
		CanScrapFn      originalCanScrap = nullptr;
		CanSelectFn     originalCanSelect = nullptr;
		CanStoreItemFn  originalCanStoreItem = nullptr;
		ScrapFn         originalScrapReference = nullptr;
		DestroyFn       originalDestroyItem = nullptr;
		GeneralPickFn   originalGeneralPick = nullptr;
		FindBodyRefFn   originalFindBodyRef = nullptr;
		GeneralFilterFn originalGeneralFilter = nullptr;
		GeneralPickFn   originalWirePick = nullptr;
		GeneralFilterFn originalWireFilter = nullptr;
		PickSortFn      originalPickSort = nullptr;
		bool            picksInstalled = false;

		// ---- The pick watch: what the general pick's ray hit, frame by frame (on whatever thread the job runs) -------------
		enum class HitVerdict : std::uint8_t
		{
			kNoRef,        // a body no reference owns (the search ends there if it is static or terrain)
			kSkipped,      // never asked the pick test: the player, a marker, a primitive, a trigger, or the search had ended
			kStandIn,      // a friend's stand-in, named the player to the engine: passed by as the player is
			kBlocked,      // the pick test refused it (the keyword; not a copy we admit): the search ends here
			kTested,       // the pick test let it through, then the filter wasn't asked (should not happen)
			kAdmitted,     // a copy the pick test let through
			kFilterNo,     // the general filter refused it: the search ends here
			kOtherBench,   // ... a copy the test admitted, of another workbench than the open one: not admitted, the search ends
			kPicked,       // the general filter took it: the highlight
			kPickedCopy,   // ... a copy the filter refused, admitted at the filter's call
		};
		struct PickHit
		{
			std::uint32_t ref = 0;
			std::uint32_t body = 0;
			bool          blockedKeyword = false;
			HitVerdict    verdict = HitVerdict::kSkipped;
		};
		// One of the cast's hits, as the collector holds them (sorted near to far), whether or not the search reached it.
		struct CastHit
		{
			std::uint32_t body = 0;
			std::uint32_t ref = 0;   // FindBodyIdRef's answer, asked by the watch (0: none, or not asked: a trigger)
			std::uint8_t  layer = 0;
			float         distance = 0.0f;  // from the ray's start, game units
		};
		struct PickRun
		{
			RE::NiPoint3                 from{};
			RE::NiPoint3                 dir{};
			std::uint32_t                cell = 0;
			void*                        world = nullptr;  // the cell's hknpBSWorld (only while a piece is watched)
			std::array<PickHit, 8>       hits{};
			std::uint32_t                count = 0;  // hits the search reached (FindBodyIdRef's calls; only the first hits.size() kept)
			std::array<CastHit, 12>      cast{};
			std::int32_t                 castCount = -1;  // the cast's hits, all of them (-1: not read)
			std::uint32_t                picked = 0;
			std::chrono::steady_clock::time_point at{};
		};
		thread_local PickRun*      currentPick = nullptr;  // set by GeneralPickHook (or WirePickHook) for the call's length
		// Each pick's last run, and its watch's last line (under pickLock).
		struct PickRecord
		{
			PickRun                               last;
			std::string                           logged;
			std::chrono::steady_clock::time_point loggedAt{};
		};
		std::mutex                 pickLock;
		PickRecord                 generalPick;            // under pickLock
		PickRecord                 wirePick;               // under pickLock
		std::atomic<std::uint32_t> wirePickRuns{ 0 };      // the wire pick's calls (each frame the placement item is a wire)
		std::atomic<std::uint32_t> wireTargets{ 0 };       // ... that found a second end the wire filter passed
		std::atomic<std::uint32_t> wireFilterCopyNo{ 0 };   // copies the wire filter refused (the first few logged, with why)
		std::atomic<std::uint32_t> wireFilterCopyYes{ 0 };  // ... and admitted, each frame one is the target (the first few logged)
		std::atomic<std::uint32_t> scrapKeys{ 0 };         // the Scrap key's scrap test asked (the gate before it open)
		std::atomic<std::uint32_t> scrapKeyNo{ 0 };        // ... and the engine's test said no
		std::atomic<std::uint32_t> pickWatch{ 0 };     // wsmode pick <ref>: that reference watched, its runs logged
		std::atomic<std::uint32_t> pickRuns{ 0 };      // the general pick's calls (each frame workshop mode is up and idle)
		std::atomic<std::uint32_t> pickCopyHits{ 0 };  // ray hits on a copy (a body of one, whatever came of it)
		std::atomic<std::uint32_t> pickCopyRefused{ 0 };  // ... that the pick test refused (not admitted: why is logged)
		std::atomic<std::uint32_t> filterAdmitted{ 0 };   // admitted copies the general filter refused, admitted at its call
		std::atomic<std::uint32_t> filterOtherBench{ 0 };  // ... not admitted there: another workbench's copy than the open one
		std::atomic<std::uint32_t> standInsPassed{ 0 };   // hits on a friend's stand-in, passed by as the player (either pick)

		std::optional<bool>        sharedDev;             // wsmode: the rule forced on or off
		bool                       hosting = false;       // Frame's a_host
		std::atomic<bool>          admitsCopies{ false };  // the hooks' gate: the rule on, in a session, not the host (set each frame)
		// Who may build at the host's settlements (SharedWorkshop::RefusesBench), as the hooks read it on any thread: whether this
		// is a friend's game in a session (set each frame), and whether our player may (the server's word, kBuildRight).
		std::atomic<bool>          friendsGame{ false };
		std::atomic<bool>          mayBuild{ true };
		std::atomic<std::uint32_t> picksAdmitted{ 0 };  // the pick test let a copy through (every frame the crosshair is on one)
		std::atomic<std::uint32_t> grabsRefused{ 0 };   // key presses only: Accept on a copy or a pending piece of ours,
		std::atomic<std::uint32_t> storesRefused{ 0 };  // Cancel (the Store key) with a copy highlighted,
		std::atomic<std::uint32_t> scrapsRefused{ 0 };  // and XButton (Scrap) on a copy (the host's setting off, or its scrap asked already)
		std::atomic<std::uint32_t> scrapsAsked{ 0 };    // the scrap confirmation's Yes on a copy: asked of the host, nothing scrapped here
		std::atomic<std::uint32_t> storesAsked{ 0 };    // the store box's Yes on a copy: asked of the host, nothing stored here
		std::atomic<std::uint32_t> scrapAllRefused{ 0 };  // the console's ScrapAll refused (InstallScrapAll: a friend's game in a session)
		std::atomic<std::uint32_t> scrapAllRun{ 0 };      // ...and run as the game does (the host's game, or out of a session)
		// A move (SharedMove). Picking a copy up is on (the rig proved the engine's grab on a copy, sharedws-move); wsmode grab off is the
		// dev switch that refuses the grab key on a copy as it was before the move.
		std::atomic<bool>          grabsCopies{ true };
		std::atomic<std::uint32_t> grabsAdmitted{ 0 };  // Accept on a copy let through to the engine's grab
		std::set<std::uint32_t>    notOwnedBenches;  // Benches::IsNotOwned, for the hooks (under copyIdsLock)

		SharedWorkshop::Requests requests;  // ours, waiting for the host's answer
		SharedWorkshop::Benches  taught;    // what the answers taught
		// What waits for the host, who is away from the settlement (WaitingOwn.h; the server's half: WaitingBuilds.h): our builds
		// told so, standing as ours meanwhile, the server's words of how each ended until our piece is here to act on, and our
		// edits and wires told so, by number. The main thread's.
		struct WaitingWord
		{
			Protocol::WaitingPiece piece;
			std::uint32_t          host = 0;
		};
		WaitingOwn::Book                                 waitingOwn;
		WaitingOwn::Notices                              waitingNotices;
		WaitingOwn::Absence                              waitingAbsent;
		std::map<std::uint32_t, WaitingWord>             waitingWords;  // by our piece's reference
		std::map<std::uint32_t, SharedWorkshop::Pending> waitingEdits;
		std::vector<Protocol::WorkshopRequest>           waitingAgain;  // asked again after a link failure, some at a time
		std::uint32_t                                    waitingCursor = 0;
		std::uint32_t                                    waitingWordCursor = 0;
		Clock::time_point                                nextWaitingLook{};
		constexpr auto                                   WAITING_LOOK_EVERY = std::chrono::milliseconds{ 250 };
		constexpr std::size_t                            WAITING_PER_LOOK = 32;
		std::uint32_t                                    waitsTold = 0;      // requests of ours told to wait
		std::uint32_t                                    waitedAdopted = 0;  // builds that waited and became the host's
		std::uint32_t                                    waitedRemoved = 0;  // ...another friend scrapped
		std::uint32_t                                    waitedGone = 0;     // ...gone here, and reported so
		std::uint32_t                                    wiresWaiting = 0;   // wires to a piece that waits: taken off
		RefSet                   madeHere;  // our pieces adopted as copies, and our wires taken off: no grid of ours may name them
		HiddenCopies::Watch      hiddenCopies;      // copies the workbench's scripts were told were scrapped: a mod may switch them off
		std::uint32_t            hiddenShown = 0;   // ...that one did, switched back on
		// A move: the copy our player holds in workshop mode (followed from the grab key to the frame the engine lets go of
		// it), whether the engine's placed event for it was seen (its drop and its cancel both place it), the moves waiting
		// for the host's answer by copy (where the copy stood, and where it was asked to), and the host's reports of the
		// held copy, kept until it is let go. The main thread, but for the grab itself: the Accept's hook admits it on the
		// UI's thread (SelectKeyHook), so every call on it is under grabLock (GrabbedCopy, GrabHolds; never held across an
		// engine call), and grabPlaced is an atomic.
		struct MoveAsked
		{
			SharedMove::Transform from;
			SharedMove::Transform to;
		};
		SharedMove::Grab                                    grab;
		std::mutex                                          grabLock;
		std::atomic<bool>                                   grabPlaced{ false };
		std::map<std::uint32_t, MoveAsked>                  movesWaiting;
		std::vector<std::pair<Key, Protocol::WorkshopItem>> heldBack;
		constexpr std::size_t                               MAX_HELD_BACK = 64;
		std::uint32_t            movesAsked = 0;
		std::uint32_t            movesLeft = 0;     // let go where it stood (a cancel, or put down in place): nothing sent
		std::uint32_t            movesPutBack = 0;  // refused, unanswered or not askable: the copy back where it stood
		std::uint32_t            requestsSent = 0;
		std::uint32_t            wiresAsked = 0;
		std::uint32_t            wiresMixed = 0;  // wires with one end ours and one a copy: taken off, refused
		std::uint32_t            wiresDetached = 0;
		std::uint32_t            answersApplied = 0;
		std::uint32_t            answersRefused = 0;
		std::uint32_t            answersLate = 0;     // no answer in ANSWER_WAIT: taken as refused
		std::uint32_t            answersUnknown = 0;  // answers to no request of ours
		std::uint32_t            adoptedHere = 0;     // our pieces that became copies of the host's
		std::uint32_t            adoptMissing = 0;    // ...that were gone by the time the answer came
		std::uint32_t            straysFound = 0;     // in-session pieces of ours a grid still named (AuditStrays)
		bool                     resendDue = false;   // welcomed after a link failure: what it kept open is asked again (SharedFrame)
		std::uint32_t            requestsResent = 0;  // asked again after a link failure (Requests::LinkLost, Resend)
		std::uint32_t            requestsReasked = 0;  // ...of them builds taken as refused whose pieces were still ours
		std::uint32_t            answersLateAdopted = 0;  // applied answers that came after ANSWER_WAIT: adopted all the same
		std::uint32_t            buildsGoneSince = 0;     // asked again, made by the host and gone since: ours went too
		std::uint32_t            lateLeft = 0;            // the host made a piece kept as ours and ours changed since, its piece not withdrawn: both stand
		std::uint32_t            withdrawsAsked = 0;      // ...the host's piece asked to go instead (OpenWithdraw)
		std::uint32_t            withdrawn = 0;           // ...and gone: ours stands alone
		std::uint32_t            answeredAtSpot = 0;      // (the host) a build asked with no memory of it, whose piece of ours stood at its spot: answered with it
		bool                     answersLost = false;     // wsmode lose (dev): builds, wires and edits done, their answers not sent (a lost answer)
		// The host's side.
		SharedWorkshop::Served served;  // the builds and wires made for friends: a request asked again is answered again
		std::uint32_t          answeredAgain = 0;
		WaitingServed::Refusals waitedRefusals;  // what waited while we were away (WaitingServed.h), asked again and again
		WaitingServed::Built    waitedBuilt;
		struct Making
		{
			Protocol::WorkshopRequest request;
			RE::ObjectRefHandle       ref;  // a build: the piece made, waiting for its 3D (and for workshop mode to close)
			Clock::time_point         since;
		};
		std::vector<Making> making;
		std::uint32_t       requestsServed = 0;
		std::uint32_t       requestsRefused = 0;
		std::uint32_t       scrapsServed = 0;  // our pieces scrapped for friends with the engine's own scrap
		std::uint32_t       storesServed = 0;  // our pieces stored for friends with the engine's own store (into our stored list)
		std::uint32_t       movesServed = 0;   // our pieces moved for friends (SharedMove::Move)
		std::uint32_t       finishedHere = 0;
		std::uint32_t       wiresMadeHere = 0;
		std::uint32_t       finishSteps = 0;
		bool                answersHeld = false;  // wsmode hold (dev): requests taken, not made or answered until wsmode serve
		// The host's own game's player id, from the welcome (0: none, a dedicated server: nothing is handed over). The copies a
		// friend may wire are the host's alone, and a wire's ends are the host's references: another friend's copies, or two
		// builders' pieces whose runtime ids collide, are never asked.
		std::atomic<std::uint32_t> hostId{ 0 };
		bool                       hostGone = false;  // the server said no host's game answers (kHostAway, kOff): nothing more is asked this session
		// Answers to builds whose piece the player was holding in workshop mode when they came (the placement item): adopted
		// once it is put down (the engine's drop links a held piece to the bench and adds it again).
		std::vector<std::pair<SharedWorkshop::Pending, Key>> adoptLater;
		std::uint32_t                                        adoptsDeferred = 0;
		// Builds placed at a friend's workbench we view, not asked of the host yet: the engine took their components from the
		// shared pile, and until those takes are answered nobody knows whether the pile could pay (another player may have
		// used it in the same moment). Storage follows each (Storage::BuildPlaced) and says which way it went: BuildSettled
		// (asked of the host now) or TakeBackBuild (the piece goes, nothing is asked). Never kept longer than HELD_BUILD_WAIT.
		struct HeldBuild
		{
			Protocol::WorkshopRequest request;
			std::uint32_t             piece = 0;
			Clock::time_point         since{};
		};
		constexpr auto         HELD_BUILD_WAIT = std::chrono::seconds{ 4 };
		std::vector<HeldBuild> heldBuilds;
		std::uint32_t          heldReplaced = 0;  // the piece just placed has the ID of one that was kept back (PlacedAnew)
		std::uint32_t          requestsHeld = 0;
		std::uint32_t          buildsTakenBack = 0;
		// What the workshop keys' hooks (the UI's thread) may know of the requests, adoptLater and our grids: set by the main
		// thread (PublishAsked, every frame; MarkAsked as it opens a request), read under askedLock (SharedWorkshop::AskedView).
		std::mutex                askedLock;
		SharedWorkshop::AskedView askedView;
		Clock::time_point         gridNamedPublished{};
		constexpr auto            GRID_NAMED_PUBLISH = std::chrono::milliseconds(250);
		// The host's wires made for friends, counted in the budget once drawn (MakeWire, CountWiresLater).
		struct WireToCount
		{
			RE::ObjectRefHandle wire;
			std::uint32_t       bench;
			Clock::time_point   since;
		};
		std::vector<WireToCount> wiresToCount;
		std::uint32_t            wiresCounted = 0;
		std::uint32_t            wiresUncounted = 0;  // drawn, but the budget's AddObject added nothing for them by WIRE_COUNT_GIVE_UP
		std::uint32_t            wiresOffUncounted = 0;      // taken off by us before they were counted: nothing taken out of the budget (Unbuild)
		std::uint32_t            wiresCountedAtRemoval = 0;  // ...by the engine's DestroyItem: counted at its destroyed event, before its removal
		constexpr auto           WIRE_COUNT_GIVE_UP = std::chrono::seconds(10);
		std::set<std::uint32_t>  unopenedTold;  // workbenches the host was told to open once (a notice each)
		std::set<std::uint32_t>  awayTold;      // players whose request came from away from its settlement (said once each, AskerAway)

		// The wire our RemoveWire is removing, while it runs (its own destroyed event leaves it to Unbuild). The main thread.
		const RE::TESObjectREFR* removingOurs = nullptr;

		// Whether the wire still waits to be counted in the budget (CountWiresLater): if so, the wait dropped. The main thread.
		bool TakeUncounted(const RE::TESObjectREFR& a_wire)
		{
			const auto before = wiresToCount.size();
			std::erase_if(wiresToCount, [&](const WireToCount& a_one) { return a_one.wire.get().get() == &a_wire; });
			return wiresToCount.size() != before;
		}

		// The destroyed event of a host's wire for a friend that CountWiresLater has not counted yet. Workshop::DestroyItem
		// (+393220, ID 2195122: the engine's scrap and store of a piece take its wires with it through +393660, ID 2195123)
		// notifies the event and then runs Workshop::Budget::RemoveObject (+3905A0, ID 2195108) on the wire, which takes off what
		// its drawn 3D holds though Budget::AddObject (+3903E0, ID 2195107) never added it. So it is added now, in the very totals
		// that removal uses, and the two net to nothing (SharedWorkshop::Uncount, kCountFirst). No BudgetScope: AddObject and
		// RemoveObject both change the four budget globals and write them to the current workbench (+3903E0, +3905A0), so the add
		// must land in the totals the engine's removal right after takes from (its own, or the scrap's or store's scope for a
		// friend); a scope of ours would add to the bench's stored totals, then the engine's removal would write its own over
		// them. Our own RemoveWire raises the event too, for the wire it is removing (removingOurs): that wire is left waiting
		// for its Unbuild's kSkip (SharedWorkshop::CountsAtDestroyed). The main thread.
		void CountBeforeEngineRemoves(RE::TESObjectREFR& a_ref)
		{
			if (wiresToCount.empty() || &a_ref == removingOurs) {
				return;
			}
			const bool waiting = TakeUncounted(a_ref);
			if (!SharedWorkshop::CountsAtDestroyed(waiting, false)) {
				return;
			}
			using ref_t = void (*)(RE::TESObjectREFR&);
			static REL::Relocation<ref_t> budget{ BUDGET_ADD_OBJECT };
			if (a_ref.Get3D()) {
				budget(a_ref);
			}
			++wiresCountedAtRemoval;
			REX::INFO("WorkshopSync: our wire {:08X} for a friend goes before it was counted in the budget: counted now, so the engine's removal of it takes out only that",
				a_ref.GetFormID());
		}

		bool RuleOn()
		{
			return sharedDev.value_or(HostRules::Get().sharedWorkshop);
		}

		bool HandsOver()
		{
			return SharedWorkshop::HandsOver(RuleOn(), HostRules::InSession(), hosting) && hostId.load() != 0 && !hostGone;
		}

		// Whether a report is the host's game's, in a friend's game under the rule: what it says of its settlements' own pieces
		// (the ones every game has, linked to the workbench) is its world's word (TryScrapWorldRef). Also for what the server
		// kept of an earlier report and sends a joiner: the host's player id is its PC's, the same in every session. Not asked
		// of hostGone: a report already made stands whether or not the host's game still answers.
		bool HostsReport(std::uint32_t a_player)
		{
			return SharedWorkshop::HandsOver(RuleOn(), HostRules::InSession(), hosting) && a_player != 0 && a_player == hostId.load();
		}

		// Whether friends may scrap the host's pieces at its settlements: the host's bSharedWorkshopEdit (in the welcome's rules
		// for a friend; the host's own game reads its own), and our player's right to build there at all (always the host's).
		// Any thread.
		bool EditAllowed()
		{
			return HostRules::Get().sharedWorkshopEdit && mayBuild.load();
		}

		bool OwnBench(RE::TESObjectREFR* a_bench);

		// Where a reference stands, as RemoteEdits compares places: its interior cell, or its worldspace.
		RemoteEdits::Spot SpotOfRef(const RE::TESObjectREFR& a_ref)
		{
			const auto  cell = a_ref.GetParentCell();
			const auto& at = a_ref.data.location;
			if (cell && cell->IsInterior()) {
				return { cell->GetFormID(), 0, at.x, at.y, at.z };
			}
			return { 0, cell && cell->worldSpace ? cell->worldSpace->GetFormID() : 0, at.x, at.y, at.z };
		}

		// Where each friend is, noted about once a second (RemoteEdits::Trail). The main thread.
		void SampleEditors(Clock::time_point a_now)
		{
			if (a_now < editorSampleAt) {
				return;
			}
			editorSampleAt = a_now + RemoteEdits::EDITOR_SAMPLE;
			for (const auto& player : RemotePlayers::List()) {
				if (player.state) {
					editorTrail.Note(player.id, a_now, RemoteEdits::SpotOf(*player.state));
				}
			}
		}

		// Where a friend's stand-in is and was in the last RemoteEdits::EDITOR_GRACE, by where their game says they are, as every
		// position check is: their latest state first, then the Trail's samples.
		std::vector<RemoteEdits::Spot> EditorSpots(std::uint32_t a_player)
		{
			std::vector<RemoteEdits::Spot> seen;
			if (const auto now = RemotePlayers::LastStateOf(a_player)) {
				seen.push_back(RemoteEdits::SpotOf(*now));
			}
			for (const auto& spot : editorTrail.Recent(a_player, Clock::now(), RemoteEdits::EDITOR_SEEN - seen.size())) {
				seen.push_back(spot);
			}
			return seen;
		}

		// Whether those places put the friend at the settlement of a_bench (RemoteEdits::JudgeEditor): in the same cell (an
		// interior) or worldspace, near its workbench or in its build area. Nothing while the workbench's place can't be read
		// here (its cell not loaded): this game can't tell, and judges again later.
		std::optional<RemoteEdits::WorldEdit> JudgeEditor(const std::vector<RemoteEdits::Spot>& a_seen, const RE::TESObjectREFR& a_bench)
		{
			return RemoteEdits::JudgeEditor(SpotOfRef(a_bench), a_seen,
				[&](const RemoteEdits::Spot& a_spot) { return InBuildArea(a_bench, RE::NiPoint3{ a_spot.x, a_spot.y, a_spot.z }); });
		}

		// A friend's report of a settlement's own piece (a move or a scrap of a plugin's reference), as it comes: a live one is
		// judged now by where its sender is and has been, against its workbench (JudgeEditor). If that can't be judged yet (the
		// workbench not found, or its cell not loaded here), the places they were in are kept with it and judged when it is
		// applied. One the session sends again (a catch-up) drops what was judged of an earlier one.
		void NoteWorldEdit(const Protocol::WorkshopItem& a_item, bool a_live)
		{
			if (!Protocol::IsShareableRef(a_item.refId) || (a_item.op != Protocol::WorkshopOp::kPlaced && a_item.op != Protocol::WorkshopOp::kScrapped)) {
				return;
			}
			const Key key{ a_item.playerId, a_item.refId };
			if (!a_live) {
				liveEdits.erase(key);
				return;
			}
			LiveEdit edit;
			edit.seen = EditorSpots(a_item.playerId);
			if (const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.workshop); IsWorkbenchAnchor(bench)) {
				edit.judged = JudgeEditor(edit.seen, *bench);
			}
			if (edit.judged) {
				edit.seen.clear();
			}
			if (liveEdits.size() >= MAX_JUDGED_EDITS && !liveEdits.contains(key)) {
				liveEdits.erase(liveEdits.begin());
			}
			liveEdits[key] = std::move(edit);
		}

		// Whether another player's move (a_move) or scrap of a piece the settlement of a_bench came with is made here
		// (RemoteEdits::WorldPieceEditApplies): the host's game's always, and so that of the friend whose game runs the settlement;
		// anyone's at a settlement our player doesn't own here;
		// at one we own, a friend's live one if they were at that settlement (NoteWorldEdit) or this game can't tell, and one the
		// session sends again unless it was refused live here this session. Counted and logged (the first few) when refused.
		bool WorldPieceEditApplies(const Protocol::WorkshopItem& a_item, RE::TESObjectREFR& a_bench, bool a_move)
		{
			const auto host = hostId.load();
			const bool lastWord = SettlementRunners::HasLastWord(a_item.playerId, host, RunnerOf(a_bench.GetFormID()));
			const Key  key{ a_item.playerId, a_item.refId };
			auto       edit = RemoteEdits::WorldEdit::kCatchUp;
			if (const auto live = liveEdits.find(key); live != liveEdits.end()) {
				if (!live->second.judged) {
					live->second.judged = JudgeEditor(live->second.seen, a_bench);  // by where they were when it came
					if (live->second.judged) {
						live->second.seen.clear();
					}
				}
				edit = live->second.judged.value_or(RemoteEdits::WorldEdit::kUnjudged);
			}
			if (RemoteEdits::WorldPieceEditApplies(lastWord, OwnBench(&a_bench), edit, refusedLive.contains(key))) {
				if (edit == RemoteEdits::WorldEdit::kLiveAt) {
					refusedLive.erase(key);
				} else if (edit == RemoteEdits::WorldEdit::kUnjudged && worldEditsUnjudged++ < 8) {
					REX::INFO("WorkshopSync: player {}'s {} of {:08X} at workbench {:08X} is made: where that workbench stands can't be read here, so where "
					          "they were can't be judged",
						a_item.playerId, a_move ? "move" : "scrap", a_item.refId, a_bench.GetFormID());
				}
				return true;
			}
			if (edit == RemoteEdits::WorldEdit::kLiveAway && refusedLive.size() < MAX_JUDGED_EDITS) {
				refusedLive.insert(key);
			}
			if (worldEditsRefused.fetch_add(1) < 8) {
				REX::INFO("WorkshopSync: player {}'s {} of {:08X}, a piece settlement {:08X} came with, is not made here: our player owns that settlement, and {}",
					a_item.playerId, a_move ? "move" : "scrap", a_item.refId, a_bench.GetFormID(),
					edit == RemoteEdits::WorldEdit::kLiveAway ? "that player was not at it" : "the same edit was refused when it came this session");
			}
			return false;
		}

		// Whether our copy with this ID is of one of the host's pieces (under copyIdsLock).
		bool HostsCopy(std::uint32_t a_id)
		{
			const auto it = copyBuilders.find(a_id);
			return it != copyBuilders.end() && it->second == hostId.load();
		}

		// ...or of a piece of that player's (whichever of their characters built it: WorkshopStore).
		bool CopyOfPlayers(std::uint32_t a_id, std::uint32_t a_player)
		{
			const auto it = copyBuilders.find(a_id);
			return it != copyBuilders.end() && WorkshopStore::PlayerOf(it->second) == a_player;
		}

		// Workshop mode's placement item and its state (PLACEMENT_ITEM): what the crosshair highlights, a new piece's ghost, or
		// the piece held.
		struct Placement
		{
			std::uint32_t handle = 0;
			bool          newItem = false;  // a new piece's ghost (Workshop::QNewItemMode)
			bool          editing = false;  // a piece held (Workshop::HasActiveEditItem)
			bool          canPlace = false;  // Workshop::CanPlaceItem: the ghost or the held piece may be put down where it is
			std::uint8_t  status = 0;        // the byte CanPlaceItem reads (a held wire: SharedWorkshop::WireStatusName)

			[[nodiscard]] bool Holds() const { return handle != 0 && (newItem || editing); }
		};

		Placement PlacementNow()
		{
			static REL::Relocation<std::uint32_t*> placement{ PLACEMENT_ITEM };
			static REL::Relocation<std::uint8_t*>  moving{ MOVING_ITEM };
			static REL::Relocation<std::uint8_t*>  active{ ACTIVE_EDIT };
			static REL::Relocation<std::uint8_t*>  canPlace{ CAN_PLACE };
			Placement p;
			p.handle = *placement;
			p.newItem = *moving == 0;
			p.editing = p.handle != 0 && *active != 0;
			p.status = *canPlace;
			p.canPlace = p.handle != 0 && p.status == 1;
			return p;
		}

		// The piece workshop mode highlights or holds, if any.
		RE::NiPointer<RE::TESObjectREFR> PlacementRef()
		{
			static REL::Relocation<RE::ObjectRefHandle*> placement{ PLACEMENT_ITEM };
			return placement->get();
		}

		// Whether the player holds this piece of ours in workshop mode (grabbed: the placement item is it, with an active edit).
		// Merely highlighted, it is not held: the crosshair on it is no reason to wait.
		bool Held(RE::TESObjectREFR& a_ref)
		{
			const auto p = PlacementNow();
			return p.editing && p.handle == a_ref.GetHandle().get_handle();
		}

		// Workshop mode's highlight taken off the pieces a request changes, before and after it, when it is on one of them (or on a
		// wire, which may be strung to one). Else the host's next grab, cancelled, would put a piece a friend just moved back to its
		// old place, and in the cell of the new one (SET_SELECTED_EDIT_ITEM). The next frame's pick highlights what the crosshair
		// is on then, with the piece's place and 3D as they are. The main thread, as the rig's own select runs.
		class HighlightOff
		{
		public:
			explicit HighlightOff(RE::TESObjectREFR& a_piece, const std::vector<RE::NiPointer<RE::TESObjectREFR>>& a_others = {})
			{
				handles.push_back(a_piece.GetHandle().get_handle());
				for (const auto& other : a_others) {
					handles.push_back(other->GetHandle().get_handle());
				}
				Clear();
			}

			~HighlightOff() { Clear(); }  // a pick between the two may have highlighted the piece halfway

			HighlightOff(const HighlightOff&) = delete;
			HighlightOff& operator=(const HighlightOff&) = delete;

		private:
			void Clear() const
			{
				const auto p = PlacementNow();
				const auto picked = p.handle != 0 ? PlacementRef() : nullptr;
				const bool wire = picked && IsWire(picked->GetObjectReference());
				if (!SharedMove::TakesHighlightOff(p.handle != 0, p.Holds(), std::ranges::find(handles, p.handle) != handles.end(), wire)) {
					return;
				}
				using select_t = void (*)(const RE::ObjectRefHandle*);
				static REL::Relocation<select_t> setSelected{ SET_SELECTED_EDIT_ITEM };
				const RE::ObjectRefHandle        nothing;
				setSelected(&nothing);
			}

			std::vector<std::uint32_t> handles;  // (a piece may be gone by the second time)
		};

		// What our player's hands are on (SharedMove::HostHands), told each frame by SharedFrame and by the Accept key's hook.
		SharedMove::HostHands hostHands;

		// While a friend's request is judged and carried out: our Accept key picks nothing up meanwhile.
		struct ServingScope
		{
			ServingScope() { hostHands.Begin(); }
			~ServingScope() { hostHands.End(); }
			ServingScope(const ServingScope&) = delete;
			ServingScope& operator=(const ServingScope&) = delete;
		};

		bool InHand(std::uint32_t a_handle)
		{
			const auto p = PlacementNow();
			return p.Holds() && p.handle == a_handle;
		}

		bool Serves()
		{
			return SharedWorkshop::Serves(RuleOn(), HostRules::InSession(), hosting);
		}

		// Whether workshop mode may pick the reference though it is a copy: the rule on here, our copy of a friend's piece, at a
		// workbench the host's game hasn't refused as not its own. On whatever thread the pick runs: only the locked sets.
		bool AdmitsCopy(const RE::TESObjectREFR& a_ref)
		{
			if (!admitsCopies.load() || !IsCopy(&a_ref)) {
				return false;
			}
			std::scoped_lock l{ copyIdsLock };
			const auto       id = a_ref.GetFormID();
			return HostsCopy(id) && !notOwnedBenches.contains(copyBenches.Of(id));
		}

		// The workbench our copy belongs to (0: none known). Any thread.
		std::uint32_t BenchOfCopy(const RE::TESObjectREFR& a_ref)
		{
			if (!IsCopy(&a_ref)) {
				return 0;
			}
			std::scoped_lock l{ copyIdsLock };
			return copyBenches.Of(a_ref.GetFormID());
		}

		// The workbench workshop mode is open at (CURRENT_WORKSHOP, the handle the general filter reads too), or 0. Any thread.
		std::uint32_t OpenBench()
		{
			static REL::Relocation<RE::ObjectRefHandle*> bench{ CURRENT_WORKSHOP };
			const auto                                   ref = bench->get();
			return ref ? ref->GetFormID() : 0;
		}

		// ---- A move (SharedMove): what both games read off a piece. The main thread. ----------------------

		// A piece that has to do with power by what it is: its power values (generated, radiated, required, passed on by
		// snapping, wire connection points) or the power keyword. Never moved for a friend, nor picked up by one.
		bool IsPowerPieceRef(const RE::TESObjectREFR& a_ref)
		{
			static REL::Relocation<RE::BGSKeyword**> keyword{ POWER_KEYWORD };
			const auto                               values = RE::ActorValue::GetSingleton();
			if (!values) {
				return true;  // nothing can be read: taken as one (refused)
			}
			const auto value = [&](const RE::ActorValueInfo* a_info) { return a_info ? a_ref.GetActorValue(*a_info) : 0.0f; };
			return SharedMove::IsPowerPiece(value(values->powerGenerated), value(values->powerRadation), value(values->powerRequired), value(values->workshopSnapTransmitsPower),
				value(values->workshopPowerConnection), *keyword && static_cast<const RE::IKeywordFormBase&>(a_ref).HasKeyword(*keyword));
		}

		// ...or by what this game holds for it: power links, or a grid that names it.
		bool TiedToPower(const RE::TESObjectREFR& a_ref)
		{
			return HasPowerLinks(a_ref) || GridNamed().contains(a_ref.GetFormID());
		}

		// Something stands on the piece: a reference linked to it with the stack keyword (the engine's own move carries those
		// along or scraps them).
		bool HasStackChildren(const RE::TESObjectREFR& a_ref)
		{
			static REL::Relocation<RE::BGSKeyword**> keyword{ STACK_KEYWORD };
			const auto                               children = a_ref.extraList ? a_ref.extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
			if (!children || !*keyword) {
				return false;
			}
			for (const auto& child : children->linkedChildren) {
				if (child.keyword == *keyword) {
					return true;
				}
			}
			return false;
		}

		// The pieces standing directly on the piece: its linked children under the stack keyword. Held (NiPointer): a move
		// of the piece and of these runs engine calls between reads.
		std::vector<RE::NiPointer<RE::TESObjectREFR>> StackChildren(const RE::TESObjectREFR& a_ref)
		{
			static REL::Relocation<RE::BGSKeyword**>      keyword{ STACK_KEYWORD };
			std::vector<RE::NiPointer<RE::TESObjectREFR>> out;
			const auto children = a_ref.extraList ? a_ref.extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
			if (!children || !*keyword) {
				return out;
			}
			for (const auto& child : children->linkedChildren) {
				if (child.keyword != *keyword) {
					continue;
				}
				RE::NiPointer<RE::TESObjectREFR> ref{ child.REFR.get() };
				if (ref && !ref->IsDeleted()) {
					out.push_back(ref);
				}
			}
			return out;
		}

		// Everything standing on the piece, and on those (never the piece itself), the nearest first; stops past
		// SharedMove::MAX_CARRIED + 1 (more is refused, and counting on is no use).
		std::vector<RE::NiPointer<RE::TESObjectREFR>> StackDescendants(const RE::TESObjectREFR& a_ref)
		{
			std::vector<RE::NiPointer<RE::TESObjectREFR>> out;
			std::vector<RE::NiPointer<RE::TESObjectREFR>> queue = StackChildren(a_ref);
			for (std::size_t i = 0; i < queue.size() && out.size() <= SharedMove::MAX_CARRIED; ++i) {
				const auto& ref = queue[i];
				if (ref.get() == &a_ref || std::ranges::any_of(out, [&](const auto& a_seen) { return a_seen == ref; })) {
					continue;  // a loop of links: counted once
				}
				out.push_back(ref);
				for (auto& child : StackChildren(*ref)) {
					queue.push_back(std::move(child));
				}
			}
			return out;
		}

		// Held, picked up this very moment, or only just put down, or standing on the piece our player holds (the engine's grab
		// carries those along): a friend's request leaves it alone.
		bool InHostsHands(RE::TESObjectREFR& a_ref)
		{
			if (Held(a_ref) || hostHands.On(a_ref.GetFormID())) {
				return true;
			}
			const auto held = PlacementNow().editing ? PlacementRef() : nullptr;
			return held && std::ranges::any_of(StackDescendants(*held), [&](const auto& a_child) { return a_child.get() == &a_ref; });
		}

		// A power link that is no wire: a piece snapped on to pass power. It is bound to where the pieces stand, so a move
		// carries none (SharedMove::MoveFacts::snappedPower).
		bool HasSnappedPower(const RE::TESObjectREFR& a_ref)
		{
			const auto links = a_ref.extraList ? a_ref.extraList->GetByType<RE::ExtraPowerLinks>() : nullptr;
			if (!links) {
				return false;
			}
			for (const auto& link : links->powerLinks) {
				const auto other = SaveGuard::LookUp<RE::TESObjectREFR>(link.formID);
				if (!other || !IsWire(other->GetObjectReference())) {
					return true;
				}
			}
			return false;
		}

		// Workshop::ItemNeedsRepair: the engine's Accept on such a piece is its repair, not a grab.
		bool EngineNeedsRepair(RE::TESObjectREFR& a_ref)
		{
			using needs_t = bool (*)(RE::TESObjectREFR*);
			static REL::Relocation<needs_t> needsRepair{ ITEM_NEEDS_REPAIR };
			return needsRepair(&a_ref);
		}

		// A remote player's stand-in (not a mirrored NPC). Any thread: Puppets' locked registry.
		bool IsStandIn(RE::TESObjectREFR& a_ref)
		{
			const auto actor = a_ref.As<RE::Actor>();
			return actor && Puppets::IsPuppet(actor);
		}

		// Why AdmitsCopy says no, for the log: each of its tests.
		std::string WhyNotAdmitted(const RE::TESObjectREFR& a_ref)
		{
			const bool       copy = IsCopy(&a_ref);
			std::scoped_lock l{ copyIdsLock };
			const auto       id = a_ref.GetFormID();
			const auto       builder = copyBuilders.find(id);
			return std::format("rule={} copy={} builder={} host={} bench={:08X} notOwned={}", admitsCopies.load(), copy,
				builder != copyBuilders.end() ? builder->second : 0, hostId.load(), copyBenches.Of(id), notOwnedBenches.contains(copyBenches.Of(id)));
		}

		// The pick watch's record of this call (GeneralPickHook), the latest hit of that reference.
		PickHit* PickHitOf(std::uint32_t a_ref)
		{
			if (!currentPick) {
				return nullptr;
			}
			const auto kept = (std::min)(currentPick->count, static_cast<std::uint32_t>(currentPick->hits.size()));
			for (auto i = kept; i > 0; --i) {
				if (currentPick->hits[i - 1].ref == a_ref) {
					return &currentPick->hits[i - 1];
				}
			}
			// A door's linked reference stands in for it: noted as its own hit while there is room. Past the kept hits a test or
			// filter call on one of them is no new hit, so nothing is counted for it (the count is FindBodyIdRef's calls).
			if (currentPick->count < currentPick->hits.size()) {
				auto& hit = currentPick->hits[currentPick->count++];
				hit.ref = a_ref;
				return &hit;
			}
			return nullptr;
		}

		bool PickBlockedHook(RE::TESObjectREFR& a_ref)
		{
			// A piece put away for the session is not to be picked (hidden: nothing to aim at).
			const bool away = putAway.Has(a_ref.GetFormID()) || WorkshopCleared::Hides(a_ref.GetFormID());
			const bool blocked = originalIsBlocked(a_ref) || away;
			const bool admit = blocked && !away && AdmitsCopy(a_ref);
			if (const auto hit = PickHitOf(a_ref.GetFormID())) {
				hit->verdict = !blocked ? HitVerdict::kTested : admit ? HitVerdict::kAdmitted : HitVerdict::kBlocked;
			}
			if (!blocked) {
				return false;
			}
			if (!admit) {
				if (currentPick && IsCopy(&a_ref) && pickCopyRefused.fetch_add(1) < 3) {
					REX::INFO("WorkshopSync: workshop mode's pick reached copy {:08X} and its test refused it: {}", a_ref.GetFormID(), WhyNotAdmitted(a_ref));
				}
				return true;
			}
			picksAdmitted.fetch_add(1);
			return false;
		}

		// Each body the pick's cast hit, as the engine names its reference (the general pick's and the wire pick's calls). A
		// friend's stand-in is named the player: the engine passes the player by (by address), and would otherwise refuse the
		// stand-in at its filter and end the general pick's search there, hiding every piece behind it (or every piece at all,
		// with the stand-in on the player's own spot).
		RE::TESObjectREFR* PickHitHook(void* a_world, std::uint32_t a_body)
		{
			auto       ref = originalFindBodyRef(a_world, a_body);
			const bool standIn = ref && IsStandIn(*ref);
			if (currentPick) {
				if (currentPick->count < currentPick->hits.size()) {
					auto& hit = currentPick->hits[currentPick->count];
					hit.ref = ref ? ref->GetFormID() : 0;
					hit.body = a_body;
					hit.blockedKeyword = ref && Blocked(*ref);
					hit.verdict = standIn ? HitVerdict::kStandIn : ref ? HitVerdict::kSkipped : HitVerdict::kNoRef;
				}
				++currentPick->count;
				if (ref && Blocked(*ref) && IsCopy(ref)) {
					pickCopyHits.fetch_add(1);
				}
			}
			if (standIn) {
				if (const auto player = RE::PlayerCharacter::GetSingleton()) {
					if (standInsPassed.fetch_add(1) < 3) {
						REX::INFO("WorkshopSync: workshop mode's pick passed by a friend's stand-in ({:08X}, body {}) as it passes the player", ref->GetFormID(), a_body);
					}
					ref = player;
				}
			}
			return ref;
		}

		// The general filter, at the pick's call: a copy the pick test admitted is admitted here too, when it belongs to the
		// workbench workshop mode is open at (the filter's build-area test, which a copy of another of the host's settlements
		// in the ray's reach would fail).
		bool PickFilterHook(void* a_lambda, RE::TESObjectREFR& a_ref)
		{
			bool       pass = originalGeneralFilter(a_lambda, a_ref);
			const auto hit = PickHitOf(a_ref.GetFormID());
			if (pass) {
				if (hit) {
					hit->verdict = HitVerdict::kPicked;
				}
			} else if (AdmitsCopy(a_ref)) {
				const auto bench = BenchOfCopy(a_ref);
				const auto open = OpenBench();
				if (bench != 0 && bench == open) {
					pass = true;
					if (hit) {
						hit->verdict = HitVerdict::kPickedCopy;
					}
					if (filterAdmitted.fetch_add(1) < 3) {
						REX::INFO("WorkshopSync: workshop mode's general filter refused copy {:08X} (no workshop item of ours); admitted at its call", a_ref.GetFormID());
					}
				} else {
					if (hit) {
						hit->verdict = HitVerdict::kOtherBench;
					}
					if (filterOtherBench.fetch_add(1) < 3) {
						REX::INFO("WorkshopSync: workshop mode's general filter refused copy {:08X} of workbench {:08X}, and so do we: workshop mode is open at {:08X}", a_ref.GetFormID(), bench, open);
					}
				}
			} else if (hit) {
				hit->verdict = HitVerdict::kFilterNo;
			}
			if (pass && currentPick) {
				currentPick->picked = a_ref.GetFormID();
			}
			return pass;
		}

		const char* VerdictName(HitVerdict a_verdict)
		{
			switch (a_verdict) {
			case HitVerdict::kNoRef:
				return "no-ref";
			case HitVerdict::kSkipped:
				return "skipped";
			case HitVerdict::kStandIn:
				return "stand-in";
			case HitVerdict::kOtherBench:
				return "other-bench";
			case HitVerdict::kBlocked:
				return "blocked";
			case HitVerdict::kTested:
				return "tested";
			case HitVerdict::kAdmitted:
				return "admitted";
			case HitVerdict::kFilterNo:
				return "filter-no";
			case HitVerdict::kPicked:
				return "picked";
			case HitVerdict::kPickedCopy:
				return "picked-copy";
			}
			return "?";
		}

		// "N hits: ref:verdict ..." (a body with no reference by its id), near to far as the cast sorted them.
		std::string DescribeHits(const PickRun& a_run)
		{
			std::string out = std::format("{} hits:", a_run.count);
			const auto  kept = (std::min)(a_run.count, static_cast<std::uint32_t>(a_run.hits.size()));
			for (std::uint32_t i = 0; i < kept; ++i) {
				const auto& hit = a_run.hits[i];
				if (hit.ref) {
					out += std::format(" {:08X}{}:{}", hit.ref, hit.blockedKeyword ? "(blocked)" : "", VerdictName(hit.verdict));
				} else {
					out += std::format(" body{}:{}", hit.body, VerdictName(hit.verdict));
				}
			}
			return out;
		}

		// "cast N hits: b<body>[=<ref>]:L<layer>@<distance> ...": every hit of the cast, near to far, whether the search reached
		// it or not (a reference only while a piece is watched; a trigger's body never asked).
		std::string DescribeCast(const PickRun& a_run)
		{
			if (a_run.castCount < 0) {
				return "cast: no hits (or its sort unhooked)";
			}
			std::string out = std::format("cast {} hits:", a_run.castCount);
			const auto  kept = (std::min)(static_cast<std::size_t>(a_run.castCount), a_run.cast.size());
			for (std::size_t i = 0; i < kept; ++i) {
				const auto& hit = a_run.cast[i];
				out += hit.ref ? std::format(" b{}={:08X}:L{}@{:.0f}", hit.body, hit.ref, hit.layer, hit.distance) : std::format(" b{}:L{}@{:.0f}", hit.body, hit.layer, hit.distance);
			}
			if (static_cast<std::size_t>(a_run.castCount) > kept) {
				out += " ...";
			}
			return out;
		}

		// The cast's collector, sorted (the pick's call at +0x3ED, right before its search): the watch reads every hit.
		void PickSortHook(void* a_collector)
		{
			originalPickSort(a_collector);
			const auto run = currentPick;
			if (!run || !a_collector) {
				return;
			}
			const auto         collector = static_cast<const std::byte*>(a_collector);
			const std::byte*   hits = nullptr;
			std::int32_t       count = 0;
			std::memcpy(&hits, collector + CAST_HITS, sizeof(hits));
			std::memcpy(&count, collector + CAST_COUNT, sizeof(count));
			run->castCount = (std::max)(count, 0);
			if (!hits || count <= 0) {
				return;
			}
			const auto kept = (std::min)(static_cast<std::size_t>(count), run->cast.size());
			for (std::size_t i = 0; i < kept; ++i) {
				const auto    hit = hits + i * CAST_STRIDE;
				float         fraction = 0.0f;
				std::uint32_t filter = 0;
				auto&         c = run->cast[i];
				std::memcpy(&fraction, hit + CAST_FRACTION, sizeof(fraction));
				std::memcpy(&c.body, hit + CAST_BODY, sizeof(c.body));
				std::memcpy(&filter, hit + CAST_FILTER, sizeof(filter));
				c.layer = static_cast<std::uint8_t>(filter & 0x7F);
				c.distance = fraction * CAST_REACH;
				// The search's own lookup, after the cast let go of the world as the search's calls are (a trigger never asked).
				if (run->world && originalFindBodyRef && c.layer != 12) {
					const auto ref = originalFindBodyRef(run->world, c.body);
					c.ref = ref ? ref->GetFormID() : 0;
				}
			}
		}

		// One run of a pick (the general pick, or the wire pick): its ray and hits recorded in a_record; with a reference watched,
		// the run logged when what the search reached changes, and again every 2 s while it doesn't (at most four lines a second).
		void WatchPick(GeneralPickFn a_original, void* a_lambda, RE::Workshop::ContextData& a_context, bool a_general, PickRecord& a_record, const char* a_what)
		{
			const auto watched = pickWatch.load();
			PickRun    run;
			run.from = a_context.lookPos;
			run.dir = a_context.lookDir;
			run.cell = a_context.parentCell ? a_context.parentCell->GetFormID() : 0;
			if (watched && a_context.parentCell) {
				if (const auto world = a_context.parentCell->GetbhkWorld()) {
					run.world = world->m_worldNP.get();  // what the pick casts through ([bhkWorld+0x60], as it reads it)
				}
			}
			run.at = std::chrono::steady_clock::now();
			currentPick = &run;
			a_original(a_lambda, a_context, a_general);
			currentPick = nullptr;
			run.world = nullptr;
			std::scoped_lock l{ pickLock };
			a_record.last = run;
			if (watched == 0) {
				return;
			}
			auto hits = DescribeHits(run);
			if ((hits == a_record.logged && run.at - a_record.loggedAt < std::chrono::seconds(2)) || run.at - a_record.loggedAt < std::chrono::milliseconds(250)) {
				return;
			}
			REX::INFO("WorkshopSync: {} watch {:08X}: ray from ({:.0f}, {:.0f}, {:.0f}) along ({:.3f}, {:.3f}, {:.3f}) in cell {:08X}; {}; picked {:08X}; {}", a_what, watched, run.from.x,
				run.from.y, run.from.z, run.dir.x, run.dir.y, run.dir.z, run.cell, hits, run.picked, DescribeCast(run));
			a_record.logged = std::move(hits);
			a_record.loggedAt = run.at;
		}

		// The general pick (each frame workshop mode is up and idle).
		void GeneralPickHook(void* a_lambda, RE::Workshop::ContextData& a_context, bool a_general)
		{
			WatchPick(originalGeneralPick, a_lambda, a_context, a_general, generalPick, "pick");
			pickRuns.fetch_add(1);
		}

		// The wire pick (each frame the placement item is a wire: one held, or one highlighted at idle): what it reached for the
		// wire's second end, and what it took (picked: the wire filter passed it, the target).
		void WirePickHook(void* a_lambda, RE::Workshop::ContextData& a_context, bool a_general)
		{
			WatchPick(originalWirePick, a_lambda, a_context, a_general, wirePick, "wire pick");
			wirePickRuns.fetch_add(1);
		}

		// The wire filter's tests of this reference as the engine reads them, and so why it refused it: no wire end for anyone
		// (neither test passes: the base can't take a wire, in any game, copy or not), or one the bench's grids already connect
		// to the wire's first end.
		std::string WireEndParts(const RE::TESObjectREFR& a_ref, bool a_refused)
		{
			static REL::Relocation<RE::BGSKeyword**>     keyword{ POWER_KEYWORD };
			static REL::Relocation<RE::ObjectRefHandle*> firstEnd{ WIRE_FIRST_END };
			const auto                                   values = RE::ActorValue::GetSingleton();
			const auto                                   info = values ? values->workshopPowerConnection : nullptr;
			const auto                                   from = firstEnd->get();
			const auto                                   base = a_ref.GetObjectReference();
			const float                                  connection = info ? a_ref.GetActorValue(*info) : 0.0f;
			const bool                                   powerKeyword = *keyword && static_cast<const RE::IKeywordFormBase&>(a_ref).HasKeyword(*keyword);
			const char* why = !a_refused                     ? "a wire end"
			                  : connection == 0 && !powerKeyword ? "no wire end in any game: its base has neither the workshopPowerConnection value nor the power keyword"
			                                                     : "the bench's grids connect it to the first end already";
			return std::format("{} (base={:08X} powerConnection={} powerKeyword={} firstEnd={:08X})", why, base ? base->GetFormID() : 0, info ? std::format("{:.0f}", connection) : "?",
				powerKeyword, from ? from.get()->GetFormID() : 0);
		}

		// The wire filter, at the wire pick's call: watched (its verdict on each hit, the target), never changed. A copy is
		// judged by the engine's own rule, as the host's own piece would be: one that can take a wire passes (counted, the
		// first few logged as admitted), one that can't is refused (counted, the first few logged with why).
		bool WireFilterHook(void* a_lambda, RE::TESObjectREFR& a_ref)
		{
			const bool pass = originalWireFilter(a_lambda, a_ref);
			if (const auto hit = PickHitOf(a_ref.GetFormID())) {
				hit->verdict = pass ? HitVerdict::kPicked : HitVerdict::kFilterNo;
			}
			if (pass) {
				if (currentPick) {
					currentPick->picked = a_ref.GetFormID();
				}
				wireTargets.fetch_add(1);
				if (IsCopy(&a_ref) && wireFilterCopyYes.fetch_add(1) < 5) {
					REX::INFO("WorkshopSync: workshop mode's wire filter admitted copy {:08X} as the wire's second end: {}", a_ref.GetFormID(), WireEndParts(a_ref, false));
				}
			} else if (IsCopy(&a_ref) && wireFilterCopyNo.fetch_add(1) < 5) {
				REX::INFO("WorkshopSync: workshop mode's wire filter refused copy {:08X} as the wire's second end: {}", a_ref.GetFormID(), WireEndParts(a_ref, true));
			}
			return pass;
		}

		// The Store hint on a copy (every frame), and the store request's own test before its yes/no box: the engine's own test
		// when the host allows a friend's store, as for any piece (a copy's base is its builder's); refused silently when the
		// host's setting is off, and on a copy of the host's wire (not served, as a scrap of one isn't). The key itself (the
		// menu's Cancel, StoreKeyHook) says why.
		bool CanStoreHook(RE::TESObjectREFR& a_ref)
		{
			if (AdmitsCopy(a_ref)) {
				if (!EditAllowed()) {
					return false;
				}
				if (IsWire(a_ref.GetObjectReference())) {
					return true;  // no recipe makes a wire, so the engine's test says no; the key asks the host (WireKeyAsk)
				}
			}
			return originalCanStore(a_ref);
		}

		// The engine's own store test, Workshop::CanStoreRef (the function itself, not the patched calls of it): what the host's
		// game asks of its piece before storing it for a friend.
		bool EngineCanStore(RE::TESObjectREFR& a_ref)
		{
			static REL::Relocation<CanStoreFn> canStore{ CAN_STORE_REF };
			return canStore(a_ref);
		}

		// The engine's own "may this be picked up" test, Workshop::WorkshopCanSelectRef (the function itself, not the patched
		// calls of it, and so there whether or not the picks are hooked): what the host's game asks of its piece before moving
		// it for a friend. It looks the reference's base up in workshop mode's list of bases that are only ever scrapped, and
		// reads nothing of workshop mode's own state (no current workbench): asked outside workshop mode as it is inside.
		bool EngineCanSelect(RE::TESObjectREFR& a_ref)
		{
			static REL::Relocation<CanSelectFn> canSelect{ WORKSHOP_CAN_SELECT_REF };
			return canSelect(a_ref);
		}

		// The Scrap hint on a copy: shown when the host allows a friend's scrap, by the engine's own test, as for any piece
		// (a copy's base is its builder's: a piece a recipe makes passes); hidden when the host's setting is off, and on a
		// copy of the host's wire (the host's game doesn't scrap a wire for a friend: ScrapKeyHook says so when pressed).
		bool CanScrapHook(RE::TESObjectREFR& a_ref, bool a_flag)
		{
			if (AdmitsCopy(a_ref)) {
				if (!EditAllowed()) {
					return false;
				}
				if (IsWire(a_ref.GetObjectReference())) {
					return true;  // (as the store hint)
				}
			}
			return originalCanScrap(a_ref, a_flag);
		}

		// The button bar's test alone (CanSelectPlacementRef's one caller is the bar's update, which passes this and the
		// engine's "needs repair" as two flags). On a copy: a wrecked one passes while friends may edit, as a wrecked piece
		// of the player's own does, so the bar offers Repair on it (the Accept asks the host: SelectKeyHook). Any other copy's
		// move hint is hidden, unless copies may be picked up here (wsmode grab on), the host allows a friend's edits and it
		// is no wire; then the engine's own test, as for any piece (the key itself decides the rest).
		bool CanSelectHook(RE::TESObjectREFR& a_ref)
		{
			if (AdmitsCopy(a_ref)) {
				if (NeedsRepair(a_ref)) {
					return EditAllowed() && originalCanSelect(a_ref);
				}
				if (!grabsCopies.load() || !EditAllowed() || IsWire(a_ref.GetObjectReference())) {
					return false;
				}
			}
			return originalCanSelect(a_ref);
		}

		// A key on a copy, refused: counted, the first few logged, and (a_say) said on the HUD (one press, one notice).
		void RefusedKey(std::atomic<std::uint32_t>& a_counter, const char* a_what, const RE::TESObjectREFR& a_ref, bool a_say = true)
		{
			if (a_counter.fetch_add(1) < 3) {
				REX::INFO("WorkshopSync: workshop mode's {} of copy {:08X} refused: the host's piece", a_what, a_ref.GetFormID());
			}
			if (a_say) {
				Hud::Notify(Text::Get("workshop.shared.no_grab"));
			}
		}

		// ---- The workshop keys' hooks: the UI's thread ------------------------------------------------------
		// Workshop mode's Scrap key (Workshop::RequestScrapPlacementItem), its Store key and its Accept (the menu's own event
		// handler, 2224981) run on the UI's thread, not the main thread (the rig, 2026-11-11: their thread ids are not the
		// frame's, while the confirmation's and the box's Yes, ScrapAcceptHook and StoreAcceptHook, are the main thread's). What
		// they read of ours is the main thread's view (askedView, under askedLock), the locked copy sets, the grab under
		// grabLock and atomics; what they would ask of the host (a repair) is handed to the main thread (MainThread::Post).

		// The main thread: what the keys may know of the requests, the builds waiting to be adopted, whether pieces are handed
		// over and (in workshop mode, a few times a second) what our grids name. Every frame (SharedFrame).
		void PublishAsked(Clock::time_point a_now)
		{
			std::vector<std::uint32_t> later;
			later.reserve(adoptLater.size());
			for (const auto& [pending, key] : adoptLater) {
				if (!pending.dropped) {
					later.push_back(pending.piece);
				}
			}
			std::optional<std::set<std::uint32_t>> named;
			if (OpenMenus::Open(OpenMenus::Menu::kWorkshop) && a_now - gridNamedPublished >= GRID_NAMED_PUBLISH) {
				gridNamedPublished = a_now;
				const auto& grids = GridNamed();
				named.emplace(grids.begin(), grids.end());
			}
			const bool       handsOver = HandsOver();
			std::scoped_lock l{ askedLock };
			askedView.Set(requests, later, handsOver);
			if (named) {
				askedView.SetGridNamed(std::move(*named));
			}
		}

		// A request just opened (the main thread), or a key's ask just handed to it: the keys see it at once.
		void MarkAsked(std::uint32_t a_piece, std::uint8_t a_op)
		{
			std::scoped_lock l{ askedLock };
			askedView.Mark(a_piece, a_op);
		}

		// The notice for a key on a piece something is asked of already: by what is asked (a scrap's when nothing says).
		const char* NoticeOfOp(std::uint8_t a_op)
		{
			if (a_op == Protocol::WorkshopRequestOp::kRepair) {
				return WorkshopDamage::PENDING_NOTICE;
			}
			return a_op == Protocol::WorkshopRequestOp::kMove ? SharedMove::PENDING_NOTICE : SharedWorkshop::PendingNotice(a_op);
		}

		// Any thread: the keys' view of what is asked.
		bool AskedOf(std::uint32_t a_id)
		{
			std::scoped_lock l{ askedLock };
			return askedView.IsAsked(a_id);
		}

		const char* AskedNoticeOf(std::uint32_t a_id)
		{
			std::optional<std::uint8_t> op;
			{
				std::scoped_lock l{ askedLock };
				op = askedView.Op(a_id);
			}
			return NoticeOfOp(op.value_or(Protocol::WorkshopRequestOp::kScrap));
		}

		// Whether something asked of the host about this reference still waits for its answer, for the Scrap and Store keys
		// (SharedWorkshop::OnScrapKey's a_pending): a copy's scrap or store asked already, or a piece of ours whose build is
		// asked (while pieces are handed over, as the grab asks it). Any thread (the view).
		bool PendingFor(bool a_copy, std::uint32_t a_id)
		{
			std::scoped_lock l{ askedLock };
			return askedView.PendingFor(a_copy, a_id);
		}

		// The copy the grab follows (0: none), and whether it is this one. Any thread.
		std::uint32_t GrabbedCopy()
		{
			std::scoped_lock l{ grabLock };
			return grab.Copy();
		}

		bool GrabHolds(std::uint32_t a_id)
		{
			std::scoped_lock l{ grabLock };
			return grab.Holds(a_id);
		}

		// The main thread: nothing followed any more (leaving, a load).
		void ClearGrab()
		{
			std::scoped_lock l{ grabLock };
			grab.Clear();
			grabPlaced = false;
		}

		// The main thread, the requests and adoptLater just cleared (leaving, a load): the keys' view says so at once. Our
		// grids are left as last set (read only in workshop mode, set again there).
		void ForgetAsked()
		{
			const bool       handsOver = HandsOver();
			std::scoped_lock l{ askedLock };
			askedView.Set(requests, {}, handsOver);
		}

		// The Scrap or Store key on a copy of the host's wire (the UI's thread): no recipe makes a wire, so the engine's own test
		// refuses it and there is no confirmation or box to open; the key asks the host at once, as a Yes would for any other
		// copy. Marked asked here (the key refuses it meanwhile), asked of the host by the main thread once it has checked the
		// copy again (gone, no longer admitted or asked meanwhile: nothing asked). A store is asked as a store (the host's reply
		// is the same: the wire is removed, nothing is stored or yielded).
		void WireKeyAsk(RE::TESObjectREFR& a_copy, bool a_store)
		{
			const auto id = a_copy.GetFormID();
			const auto base = a_copy.GetObjectReference();
			const auto generation = loadGeneration.load();
			MarkAsked(id, a_store ? Protocol::WorkshopRequestOp::kStore : Protocol::WorkshopRequestOp::kScrap);
			MainThread::Post([held = RE::NiPointer<RE::TESObjectREFR>{ &a_copy }, id, base, generation, a_store] {
				if (generation != loadGeneration.load() || !StillSame(held.get(), id, base, true) || held->IsDisabled() || !AdmitsCopy(*held)) {
					REX::INFO("WorkshopSync: the {} of the host's wire {:08X} not asked: it went or is no longer the host's copy before the ask ran", a_store ? "store" : "scrap", id);
					return;
				}
				if (a_store) {
					AskStore(*held);
				} else {
					AskScrap(*held);
				}
			});
		}

		// A wrecked copy's Repair, pressed (the UI's thread): marked asked at once, and asked of the host by the main thread,
		// where the requests live, once it has checked the copy again (gone, no longer admitted, mended or asked meanwhile:
		// nothing asked).
		void PostRepair(RE::TESObjectREFR& a_copy)
		{
			const auto id = a_copy.GetFormID();
			const auto base = a_copy.GetObjectReference();
			const auto generation = loadGeneration.load();
			MarkAsked(id, Protocol::WorkshopRequestOp::kRepair);
			// (as a posted workshop event, OnMain: a load between the press and the ask leaves the old world's reference, whose
			// id may name another form by then)
			MainThread::Post([held = RE::NiPointer<RE::TESObjectREFR>{ &a_copy }, id, base, generation] {
				if (generation != loadGeneration.load() || !StillSame(held.get(), id, base, true) || held->IsDisabled() || !AdmitsCopy(*held) ||
					!NeedsRepair(*held)) {
					++repairsNotAsked;
					REX::INFO("WorkshopSync: the repair of our copy {:08X} not asked: it went, was mended or is no longer the host's copy before the ask ran", id);
					return;
				}
				if (IsPendingPiece(id)) {
					++repairsNotAsked;
					Hud::Notify(Text::Get(PendingNoticeOf(id)));
					return;
				}
				AskRepair(*held);
			});
		}

		// The grab key on the host's copy (SharedMove::OnGrabKey). With copies not picked up here (the switch off) it is refused
		// as before the move. Admitted, the engine's own test decides and its grab is followed (SharedFrame): the drop is asked
		// of the host, a cancel sends nothing. A power piece, one something stands on, a wire, an actor and a damaged piece
		// (the key is its repair) are refused here, so the engine's grab never takes them off a grid or a stack in this game.
		// The UI's thread (the Accept's hook): the views, the grab under its lock.
		bool GrabKeyOnCopy(RE::TESObjectREFR& a_ref)
		{
			if (!grabsCopies.load()) {
				RefusedKey(grabsRefused, "grab", a_ref);
				return false;
			}
			const auto            id = a_ref.GetFormID();
			SharedMove::GrabFacts facts;
			facts.hostsCopy = true;
			facts.grabOn = true;
			facts.editAllowed = EditAllowed();
			facts.wire = IsWire(a_ref.GetObjectReference());
			facts.actor = a_ref.As<RE::Actor>() != nullptr;
			facts.rack = IsRackBase(a_ref.GetObjectReference());
			facts.damaged = EngineNeedsRepair(a_ref);
			facts.power = IsPowerPieceRef(a_ref);
			{
				std::scoped_lock l{ askedLock };
				facts.tied = askedView.GridNames(id);  // (TiedToPower, from the main thread's view of our grids)
				facts.pending = askedView.IsAsked(id);
			}
			facts.tied = facts.tied || HasPowerLinks(a_ref);
			facts.stacked = HasStackChildren(a_ref);
			// Any grab that is followed, taken or not: a second key before the engine shows the first copy as held would
			// otherwise replace it, and a copy the engine took after all would be followed by nobody to its drop.
			facts.holding = GrabbedCopy() != 0;
			const auto key = SharedMove::OnGrabKey(facts);
			if (key == SharedMove::GrabKey::kAdmit) {
				if (!originalCanSelect(a_ref)) {
					return false;
				}
				const auto bench = BenchOfCopy(a_ref);
				const auto from = TransformOf(a_ref);
				bool       admitted = false;
				{
					std::scoped_lock l{ grabLock };
					admitted = grab.Admit(id, bench, from, Clock::now());
					if (admitted) {
						grabPlaced = false;
					}
				}
				if (!admitted) {
					RefusedKey(grabsRefused, "grab", a_ref);  // (a grab followed already: another key came between the test and here)
					return false;
				}
				grabsAdmitted.fetch_add(1);
				REX::INFO("WorkshopSync: the grab of our copy {:08X} let through to the engine: where it is put down is asked of the host", id);
				return true;
			}
			if (grabsRefused.fetch_add(1) < 3) {
				REX::INFO("WorkshopSync: the grab of our copy {:08X} refused (edit={} wire={} actor={} damaged={} power={} tied={} stacked={} pending={} holding={})", id, facts.editAllowed,
					facts.wire, facts.actor, facts.damaged, facts.power, facts.tied, facts.stacked, facts.pending, facts.holding);
			}
			const auto notice = key == SharedMove::GrabKey::kRefusePending ? AskedNoticeOf(id) : SharedMove::Notice(key);
			Hud::Notify(Text::Get(notice ? notice : "workshop.shared.no_grab"));
			return false;
		}

		// The menu's Accept on the highlighted piece (the grab, or a repair): on the UI's thread (the menu's user event handler).
		bool SelectKeyHook(RE::TESObjectREFR& a_ref)
		{
			if (!hostHands.OnAccept(a_ref.GetFormID(), Clock::now())) {
				REX::INFO("WorkshopSync: the Accept on {:08X} did nothing: a friend's request was being carried out that very moment", a_ref.GetFormID());
				return false;
			}
			if (AdmitsCopy(a_ref)) {
				// On a wrecked copy the Accept is workshop mode's Repair: asked of the host, never run here (false: the menu goes
				// on to neither its own repair, which would take the cost from this player, nor the grab). On any other copy it is
				// the grab (SharedMove), which refuses a damaged copy besides.
				const auto id = a_ref.GetFormID();
				switch (WorkshopDamage::OnAccept(NeedsRepair(a_ref), AskedOf(id), EditAllowed())) {
				case WorkshopDamage::Press::kAsk:
					PostRepair(a_ref);
					return false;
				case WorkshopDamage::Press::kPending:
					++repairsNotAsked;
					Hud::Notify(Text::Get(AskedNoticeOf(id)));
					return false;
				case WorkshopDamage::Press::kOff:
					++repairsNotAsked;
					Hud::Notify(Text::Get(WorkshopDamage::OFF_NOTICE));
					return false;
				case WorkshopDamage::Press::kNotDamaged:
					break;
				}
				return GrabKeyOnCopy(a_ref);  // (SharedMove) refused as ever unless copies are picked up here
			}
			// A piece of ours still waiting for the host's answer: picked up, it would be put down as a moved piece (linked to
			// our bench again, snapped again) just as it becomes the host's.
			if (PendingFor(false, a_ref.GetFormID())) {
				grabsRefused.fetch_add(1);
				Hud::Notify(Text::Get("workshop.shared.pending"));
				return false;
			}
			return originalCanSelect(a_ref);
		}

		// The Scrap or Store key on a piece of ours whose build still waits for the host's answer: refused. Scrapped or stored
		// here now, it would pay us back (or enter our stored list) while the host's game builds its own piece, which comes
		// back as a copy. Counted, the first few logged, said on the HUD. The other reference that is no copy and has something
		// asked of it is the settlement's own piece (one the game's data placed) whose scrap or store is asked of the host
		// (AskWorld): refused the same way, with the notice of what is asked.
		void RefusedOwnPending(std::atomic<std::uint32_t>& a_counter, const char* a_what, std::uint32_t a_id)
		{
			const bool world = Protocol::IsShareableRef(a_id);
			if (a_counter.fetch_add(1) < 3) {
				REX::INFO("WorkshopSync: workshop mode's {} of {} {:08X} refused: {} still waits for the host's answer", a_what, world ? "the settlement's own" : "our", a_id,
					world ? "what was asked of it" : "its build");
			}
			Hud::Notify(Text::Get(world ? AskedNoticeOf(a_id) : "workshop.shared.pending"));
		}

		// The menu's Store key (Cancel with nothing held, on the highlighted piece): on the host's copy, refused with a notice when
		// the host's setting is off or something is asked of that copy already (SharedWorkshop::OnStoreKey); else the engine's
		// own test (CanStoreHook inside it) and, when it says yes, the engine's yes/no box, whose Yes asks the host
		// (StoreAcceptHook). A copy the engine's own test refuses is counted, not said: Cancel on a piece that can't be stored is
		// workshop mode's own Cancel, as before, with no notice. A piece of ours whose build still waits for the host's answer
		// is refused with a notice too (RefusedOwnPending). The UI's thread: the views only.
		bool StoreKeyHook()
		{
			const auto ref = PlacementRef();
			const bool copy = ref && AdmitsCopy(*ref);
			if (ref) {
				const auto id = ref->GetFormID();
				switch (SharedWorkshop::OnStoreKey(copy, EditAllowed(), IsWire(ref->GetObjectReference()), PendingFor(copy, id))) {
				case SharedWorkshop::ScrapKey::kRefuseEditOff:
					if (storesRefused.fetch_add(1) < 3) {
						REX::INFO("WorkshopSync: workshop mode's store of copy {:08X} refused: the host's bSharedWorkshopEdit is off", id);
					}
					Hud::Notify(Text::Get("workshop.shared.edit_off"));
					return false;
				case SharedWorkshop::ScrapKey::kAskWire:
					WireKeyAsk(*ref, true);
					return false;  // (no engine box for a wire: the host removes it)
				case SharedWorkshop::ScrapKey::kRefusePending:
					storesRefused.fetch_add(1);
					Hud::Notify(Text::Get(AskedNoticeOf(id)));
					return false;
				case SharedWorkshop::ScrapKey::kRefuseOwnPending:
					RefusedOwnPending(storesRefused, "store", id);
					return false;
				case SharedWorkshop::ScrapKey::kAsk:  // the engine's test and its box as for any piece; its Yes asks the host
				case SharedWorkshop::ScrapKey::kEngine:
					break;
				}
			}
			const bool may = originalCanStoreItem();
			if (!may && copy) {
				RefusedKey(storesRefused, "store", *ref, false);  // the engine's own test refused the copy, as it would its builder's piece
			}
			return may;
		}

		// WorkshopCanScrapRef's parts for this reference, as the engine reads them (CAN_SCRAP_REF, SCRAP_BLOCK_KEYWORD,
		// CONTAINER_CAN_HOLD_FORM), and the test that refused it (SharedWorkshop::ScrapRefusal, its order the engine's): for
		// a_flag as the caller asks it (the Scrap key and the Scrap button ask false). A wire fails at recipe=false in any
		// game: no recipe makes BlackWireSpline01, so the engine never marks its base (inGameFormFlags bit 0).
		std::string ScrapParts(const RE::TESObjectREFR& a_ref, bool a_flag = false)
		{
			static REL::Relocation<RE::BGSKeyword**> keyword{ SCRAP_BLOCK_KEYWORD };
			static REL::Relocation<std::uint8_t*>    gate{ SCRAP_GATE };
			using hold_t = bool (*)(RE::TESBoundObject*);
			static REL::Relocation<hold_t> canHold{ CONTAINER_CAN_HOLD_FORM };
			const auto                     base = a_ref.GetObjectReference();
			SharedWorkshop::ScrapFacts     facts;
			facts.base = base != nullptr;
			facts.blockKeyword = *keyword && static_cast<const RE::IKeywordFormBase&>(a_ref).HasKeyword(*keyword);
			if (base) {
				const auto type = base->GetFormType();
				facts.inventoryType = type == RE::ENUM_FORM_ID::kARMO || type == RE::ENUM_FORM_ID::kMISC || type == RE::ENUM_FORM_ID::kWEAP;
				facts.loose = a_ref.IsProjectile() == nullptr && canHold(base);
				facts.recipe = (base->inGameFormFlags & 1) != 0;  // an actor's is its actor base's: close enough for a log
				facts.miscComponents = type == RE::ENUM_FORM_ID::kMISC && static_cast<const RE::TESObjectMISC*>(base)->componentData != nullptr;
			}
			facts.objectInstance = a_ref.extraList && a_ref.extraList->HasType(RE::EXTRA_DATA_TYPE::kObjectInstance);
			const auto fail = SharedWorkshop::ScrapRefusal(facts, a_flag);
			return std::format("failed={} (base={:08X} baseType={:02X} blockKeyword={} inventoryType={} loose={} recipe={} miscComponents={} objectInstance={} actor={} gate={})",
				SharedWorkshop::ScrapFailName(fail), base ? base->GetFormID() : 0, base ? std::to_underlying(base->GetFormType()) : 0, facts.blockKeyword, facts.inventoryType, facts.loose,
				facts.recipe, facts.miscComponents, facts.objectInstance, a_ref.GetFormType() == RE::ENUM_FORM_ID::kACHR, *gate);
		}

		// The Scrap key (Workshop::RequestScrapPlacementItem, only the menu's XButton calls it, and only past its gate,
		// SCRAP_GATE). Each press logged with the engine's answer: a press that never comes here never got past the gate (or
		// the menu); one that does and is refused, the engine's scrap test refused the piece (its parts said). A piece of ours
		// whose build still waits for the host's answer is refused before the engine is asked (RefusedOwnPending). The UI's
		// thread: the views only.
		bool ScrapKeyHook(RE::TESObjectREFR& a_ref, bool a_flag)
		{
			const bool copy = AdmitsCopy(a_ref);
			switch (SharedWorkshop::OnScrapKey(copy, EditAllowed(), IsWire(a_ref.GetObjectReference()), PendingFor(copy, a_ref.GetFormID()))) {
			case SharedWorkshop::ScrapKey::kRefuseEditOff:
				if (scrapsRefused.fetch_add(1) < 3) {
					REX::INFO("WorkshopSync: workshop mode's scrap of copy {:08X} refused: the host's bSharedWorkshopEdit is off", a_ref.GetFormID());
				}
				Hud::Notify(Text::Get("workshop.shared.edit_off"));
				return false;
			case SharedWorkshop::ScrapKey::kAskWire:
				WireKeyAsk(a_ref, false);
				return false;  // (no engine confirmation for a wire: the host removes it)
			case SharedWorkshop::ScrapKey::kRefusePending:
				scrapsRefused.fetch_add(1);
				Hud::Notify(Text::Get(AskedNoticeOf(a_ref.GetFormID())));
				return false;
			case SharedWorkshop::ScrapKey::kRefuseOwnPending:
				RefusedOwnPending(scrapsRefused, "scrap", a_ref.GetFormID());
				return false;
			case SharedWorkshop::ScrapKey::kAsk:  // the engine's test and its confirmation as for any piece; its Yes asks the host (ScrapAcceptHook)
			case SharedWorkshop::ScrapKey::kEngine:
				break;
			}
			const bool may = originalCanScrap(a_ref, a_flag);
			scrapKeys.fetch_add(1);
			if (!may) {
				scrapKeyNo.fetch_add(1);
			}
			REX::INFO("WorkshopSync: workshop mode's Scrap key on {:08X}: the engine's scrap test said {} ({})", a_ref.GetFormID(), may ? "yes (its confirmation opens)" : "no",
				ScrapParts(a_ref, a_flag));
			return may;
		}

		void NoteNotOwned(std::uint32_t a_bench)
		{
			taught.NotOwned(a_bench);
			std::scoped_lock l{ copyIdsLock };
			notOwnedBenches.insert(a_bench);
		}

		void NoteOwned(std::uint32_t a_bench)
		{
			taught.Owned(a_bench);
			std::scoped_lock l{ copyIdsLock };
			notOwnedBenches.erase(a_bench);
		}

		// A settlement the host's game owns: the way a settlement becomes the player's (WorkshopScript.SetOwnedByPlayer) makes the
		// player's NPC the workbench's owner, and losing it clears that; PlayerFaction counts too (Storage.cpp's OwnBench).
		// RadiantRules::StartsOwned is another question on purpose (a job script's own test, GetActorOwner, which gives no
		// faction): neither is to be made like the other.
		bool OwnBench(RE::TESObjectREFR* a_bench)
		{
			const auto owner = a_bench ? a_bench->GetOwner() : nullptr;
			return owner && (owner->GetFormID() == 0x00000007 || owner->GetFormID() == 0x0001C21C);
		}

		void PushShared(std::vector<std::uint8_t> a_packet)
		{
			std::scoped_lock l{ outLock };
			if (!outgoing.Push({ std::move(a_packet), 0 })) {
				++dropped;
			}
		}

		// Our request to the host's game. One the server would refuse (a place, angle or scale the engine handed us as no
		// finite number) is not sent: it goes as one never answered, as one dropped with the queue full does.
		void PushShared(const Protocol::WorkshopRequest& a_request)
		{
			if (!Protocol::IsValid(a_request)) {
				if (unsoundRequests++ == 0) {
					REX::WARN("WorkshopSync: a request ({} at workbench {:08X}) is not sent: its numbers are none the server takes", static_cast<int>(a_request.op), a_request.workshop);
				}
				return;
			}
			Trace::Mark(Trace::MarkId::kWsRequest, a_request.target != 0 ? a_request.target : a_request.base, a_request.op);  // the engine trace's ring, when it records
			PushShared(Protocol::Encode(a_request, Protocol::MessageType::kReportWorkshopRequest));
		}

		// The ends of a wire: the references its power links name that are no wire.
		std::vector<RE::NiPointer<RE::TESObjectREFR>> EndsOf(const RE::TESObjectREFR& a_wire)
		{
			std::vector<RE::NiPointer<RE::TESObjectREFR>> ends;
			const auto                                    links = a_wire.extraList ? a_wire.extraList->GetByType<RE::ExtraPowerLinks>() : nullptr;
			if (!links) {
				return ends;
			}
			for (const auto& link : links->powerLinks) {
				RE::NiPointer<RE::TESObjectREFR> end{ SaveGuard::LookUp<RE::TESObjectREFR>(link.formID) };
				if (end && !IsWire(end->GetObjectReference())) {
					ends.push_back(end);
				}
			}
			return ends;
		}

		// The key of our copy with this ID, if it is one.
		std::optional<Key> KeyOfCopy(std::uint32_t a_id)
		{
			for (const auto& [key, copy] : copies) {
				if (copy.id == a_id && !copy.gone) {
					const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
					return !ref || IsCopy(ref) ? std::optional{ key } : std::nullopt;  // (another reference may have a lost copy's ID)
				}
			}
			return std::nullopt;
		}

		// Workshop mode's current workbench set to a_bench while this lives, and put back after (the engine's finish reads it).
		// How many of our BenchScopes are open, and what the engine itself held as current before the outermost one set the
		// piece's bench there: the budget's "live" decision must read the engine's own value, never ours (a finish runs inside
		// a BenchScope, so the static always names the piece's bench then).
		std::uint32_t benchScopes = 0;
		std::uint32_t engineBench = 0;

		struct BenchScope
		{
			std::uint32_t* current;
			std::uint32_t  before;

			explicit BenchScope(RE::TESObjectREFR& a_bench)
			{
				static REL::Relocation<std::uint32_t*> handle{ CURRENT_WORKSHOP };
				current = handle.get();
				before = *current;
				if (benchScopes++ == 0) {
					engineBench = before;
				}
				*current = a_bench.GetHandle().get_handle();
			}

			~BenchScope()
			{
				*current = before;
				--benchScopes;
			}

			BenchScope(const BenchScope&) = delete;
			BenchScope& operator=(const BenchScope&) = delete;
		};

		// The workbench the engine itself holds as current: the static, unless one of our scopes has set it (then what it was before).
		std::uint32_t EngineBench()
		{
			static REL::Relocation<std::uint32_t*> current{ CURRENT_WORKSHOP };
			return benchScopes > 0 ? engineBench : *current;
		}

		// The budget's totals made the workbench's for an AddObject or RemoveObject on one of its pieces, and put back after:
		// live as they are when workshop mode is open at this very workbench (the engine loaded them there); otherwise the
		// four globals saved, loaded from the workbench (Budget::Initialize, as workshop mode's entry does), and restored,
		// with the current workbench set meanwhile so the result is written to the bench.
		struct BudgetScope
		{
			bool                                  live;
			std::array<std::uint32_t*, 4>         globals{};
			std::array<std::uint32_t, 4>          saved{};
			std::optional<BenchScope>             bench;

			explicit BudgetScope(RE::TESObjectREFR& a_bench)
			{
				using init_t = void (*)(RE::TESObjectREFR&);
				static REL::Relocation<std::uint32_t*> current{ CURRENT_WORKSHOP };
				static REL::Relocation<std::uint32_t*> triangles{ BUDGET_TRIANGLES };
				static REL::Relocation<std::uint32_t*> draws{ BUDGET_DRAWS };
				static REL::Relocation<std::uint32_t*> maxTriangles{ BUDGET_MAX_TRIANGLES };
				static REL::Relocation<std::uint32_t*> maxDraws{ BUDGET_MAX_DRAWS };
				static REL::Relocation<init_t>         initialize{ BUDGET_INITIALIZE };
				// The engine's own current workbench (what it had before any scope of ours, which a finish runs inside), and the menu
				// open: then the totals are this bench's, live (SharedWorkshop::BudgetLive).
				live = SharedWorkshop::BudgetLive(EngineBench(), a_bench.GetHandle().get_handle(), OpenMenus::Open(OpenMenus::Menu::kWorkshop));
				if (live) {
					return;
				}
				globals = { triangles.get(), draws.get(), maxTriangles.get(), maxDraws.get() };
				for (std::size_t i = 0; i < globals.size(); ++i) {
					saved[i] = *globals[i];
				}
				bench.emplace(a_bench);
				initialize(a_bench);
			}

			~BudgetScope()
			{
				if (!live) {
					for (std::size_t i = 0; i < globals.size(); ++i) {
						*globals[i] = saved[i];
					}
				}
			}

			BudgetScope(const BudgetScope&) = delete;
			BudgetScope& operator=(const BudgetScope&) = delete;
		};

		// Workshop mode's "new item mode" byte set to 0 (a new piece being placed) for the finish of a piece of ours, as the
		// engine has it while a ghost is confirmed, and put back after: MakeReferenceStatic then starts the piece's scripts,
		// sends its loaded event and sets its power's initial state, as for any new piece.
		struct NewItemScope
		{
			std::uint8_t* byte;
			std::uint8_t  before;

			NewItemScope()
			{
				static REL::Relocation<std::uint8_t*> moving{ MOVING_ITEM };
				byte = moving.get();
				before = *byte;
				*byte = 0;
			}

			~NewItemScope() { *byte = before; }

			NewItemScope(const NewItemScope&) = delete;
			NewItemScope& operator=(const NewItemScope&) = delete;
		};

		// A wire off every grid that names it, while it still has its power links: the grid finds the wire's ends through them, so the
		// edge stays in the grid (the rig: a scrapped wire still named as a connector) if the links are dropped first, as Unbuild does.
		void RemoveWireFromGrids(RE::TESObjectREFR& a_wire)
		{
			using remove_t = void (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&);
			static REL::Relocation<remove_t> removeItem{ REMOVE_GRID_ITEM };
			const auto                       id = a_wire.GetFormID();
			for (const auto other : PowerBenches()) {
				if (GridsName(other, id)) {
					removeItem(WorkshopDataOf(other), a_wire);
				}
			}
			gridNamedFrame = ~0ull;
		}

		// A piece the settlement came with, loose here, onto its workbench as the engine's drop of a moved one does it:
		// Workshop::SetIsWorkshopItem(ref, true, bench), the call the finish of a build starts with (Step::kLink).
		void LinkToBench(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench)
		{
			using link_t = void (*)(RE::TESObjectREFR&, bool, RE::TESObjectREFR*);
			static REL::Relocation<link_t> link{ SET_IS_WORKSHOP_ITEM };
			link(a_ref, true, &a_bench);
			static std::uint32_t logged = 0;
			if (logged++ < 16) {
				REX::INFO("WorkshopSync: {:08X}, {}, linked to workbench {:08X} here too{}", a_ref.GetFormID(),
					Protocol::IsRuntimeRef(a_ref.GetFormID()) ? "a piece built there that had lost its link" : "a piece the settlement came with", a_bench.GetFormID(),
					BenchOf(a_ref) == &a_bench ? "" : " (not written: the engine didn't take it, or a quest's alias answers for it)");
			}
		}

		// Off the workbench it is linked to, as the engine unlinks a piece: Workshop::SetIsWorkshopItem(ref, false, bench)
		// (+3859F0, ID 2194972) drops the WorkshopItem link and, given the bench, takes the reference off the special refs of the
		// bench's location (+49F140, ID 2199648; DestroyItem does the same two). A bare SetLinkedRef(nullptr, WorkshopItem) did
		// the first half only, leaving the location naming a reference that is no longer the workbench's (or gone).
		void UnlinkFromBench(RE::TESObjectREFR& a_ref)
		{
			using link_t = void (*)(RE::TESObjectREFR&, bool, RE::TESObjectREFR*);
			static REL::Relocation<link_t> link{ SET_IS_WORKSHOP_ITEM };
			if (const auto bench = BenchOf(a_ref)) {
				link(a_ref, false, bench);
			}
		}

		// Takes a piece off our workshop: off every grid that names it, its power links, its workbench and, a_budgeted, its
		// budget. For a piece of ours adopted as the host's copy, and for a wire of ours taken off the moment it was strung
		// (both counted in the budget by the engine's placement: taken out again), and for a copy the engine's wiring tied in
		// (never counted: a wire's placement adds only the wire, and links the ends; the budget is left alone). Not a word of
		// the power audit's warnings: this is the rule's own doing. A host's wire for a friend that CountWiresLater has not counted
		// yet (a friend's scrap or store of it at once, or a neighbour's PowerOff) is never in the budget: Budget::RemoveObject
		// (+3905A0, ID 2195108) would take it off all the same, so it is not asked, and the wait to count it is dropped (a wire
		// strung again after, PowerOn, waits anew) (SharedWorkshop::Uncount, kSkip).
		void Unbuild(RE::TESObjectREFR& a_ref, RE::TESObjectREFR* a_bench, bool a_budgeted)
		{
			using remove_t = void (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&);
			using disconnect_t = void (*)(RE::TESObjectREFR&);
			using budget_t = void (*)(RE::TESObjectREFR&);
			static REL::Relocation<remove_t>     removeItem{ REMOVE_GRID_ITEM };
			static REL::Relocation<disconnect_t> disconnect{ DISCONNECT_SPLINE };
			static REL::Relocation<budget_t>     budgetRemove{ BUDGET_REMOVE_OBJECT };
			const auto                           id = a_ref.GetFormID();
			if (a_bench) {
				powerBenches.insert(a_bench->GetFormID());
			}
			if (HasPowerLinks(a_ref)) {
				disconnect(a_ref);  // a wire: out of its ends' links; a piece: its wires' and snapped neighbours' links dropped
			}
			for (const auto other : PowerBenches()) {
				if (GridsName(other, id)) {
					removeItem(WorkshopDataOf(other), a_ref);
				}
			}
			const auto uncount = SharedWorkshop::Uncount(a_budgeted && TakeUncounted(a_ref), false);
			if (uncount == SharedWorkshop::WireUncount::kSkip) {
				++wiresOffUncounted;
				REX::INFO("WorkshopSync: our wire {:08X} for a friend taken off before it was counted in the budget: nothing taken out of it", id);
			} else if (a_budgeted && a_bench && a_ref.Get3D()) {
				BudgetScope scope{ *a_bench };  // the bench's own totals, less this piece, written to the bench
				budgetRemove(a_ref);
			}
			UnlinkFromBench(a_ref);
			gridNamedFrame = ~0ull;  // the grids changed
		}

		void RecountBench(RE::TESObjectREFR& a_bench)
		{
			using bench_t = void (*)(RE::TESObjectREFR&);
			static REL::Relocation<bench_t> powerRating{ CALCULATE_POWER_RATING };
			static REL::Relocation<bench_t> recount{ RECALCULATE_RESOURCES };
			powerRating(a_bench);
			recount(a_bench);
		}

		// A wire our workshop mode just strung to (or between) copies: off our grid, its ends' links and our workbench, and
		// gone, in this same frame, so no save can hold it (the audit nets what this misses). The ends that are copies are
		// taken off whatever the engine's placement tied them into (the grid, a bench link).
		void DetachWire(RE::TESObjectREFR& a_wire, const std::vector<RE::NiPointer<RE::TESObjectREFR>>& a_ends, RE::TESObjectREFR* a_bench)
		{
			Unbuild(a_wire, a_bench, true);  // the engine's placement counted the wire in the budget
			for (const auto& end : a_ends) {
				if (IsCopy(end.get())) {
					Unbuild(*end, a_bench, false);  // ...and only linked the ends: never counted, so never taken out
				}
			}
			UnlinkFromBench(a_wire);
			Bury(a_wire);
			// Our bench's power rating and resources once more without it (as Adopt does): the engine's placement counted the
			// copy ends as powered through the wire, which our grid no longer holds.
			if (a_bench) {
				RecountBench(*a_bench);
			}
			madeHere.Add(a_wire.GetFormID(), a_wire.GetHandle().get_handle());
			++wiresDetached;
		}

		// Our piece becomes our copy of the host's (the answer named it): off our workshop, blocked from workshop mode and kept
		// under the host's key, as any copy. The host's own report of it (its placed event) finds the copy kept, or found
		// ours standing at the spot already and made none.
		// The destroyed event for a piece of ours that stops being ours (adopted as the host's, or deleted before a save or on
		// leaving): what Workshop::FinishDestroyItem notifies for a scrap, which the workshop scripts answer with
		// OnWorkshopObjectDestroyed, undoing what the placed event did for the piece as ours (a settler's assignment to a bed
		// or a crop, the workshop's counts). Without it a save keeps the assignment for a reference that is the host's, or
		// gone. Mods listening for WorkshopObjectDestroyed hear it as a scrap (docs/DESIGN.md).
		void NotifyDestroyed(RE::TESObjectREFR* a_bench, RE::TESObjectREFR& a_ref)
		{
			if (!a_bench) {
				return;
			}
			using source_t = RE::BSTEventSource<RE::Workshop::ItemDestroyedEvent>* (*)();
			static REL::Relocation<source_t> source{ DESTROYED_EVENT_SOURCE };
			if (const auto events = source()) {
				RE::Workshop::ItemDestroyedEvent event{ RE::NiPointer<RE::TESObjectREFR>{ a_bench }, RE::NiPointer<RE::TESObjectREFR>{ &a_ref } };
				events->Notify(event);
			}
		}

		// The host's game scrapped or stored one of its settlement's own pieces (a pre-placed crop, bed or pump: the same
		// reference in every game, linked to the workbench), and ours goes with it (TryScrapWorldRef): out of this game's
		// workshop as the engine's own store would take it, in the order every piece of ours that stops being ours leaves in
		// (DropPending). The workbench's scripts are told first, while the piece is still linked (the destroyed event:
		// OnWorkshopObjectDestroyed frees its settler and takes it out of the workshop's counts); then off the grids, its power
		// links, the budget and the workbench (Unbuild); switched off, as scrapped junk is (never deleted: it is a plugin's
		// reference); and the workbench counted again without it. Our own sink hears the event too, and would report the
		// piece scrapped by us: the ledger says it is reported already (the host's report is why we are here). The main thread.
		void TakeOutHostsPiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench)
		{
			MainThread::Assert("WorkshopSync::TakeOutHostsPiece");
			Gifts::ContainerGoing(a_ref.GetFormID());  // our copies of the gifts in it leave it first
			const RE::NiPointer<RE::TESObjectREFR> ref{ &a_ref };      // held across the event (scripts run on it)
			const RE::NiPointer<RE::TESObjectREFR> bench{ &a_bench };
			const auto                             id = a_ref.GetFormID();
			const auto                             base = a_ref.GetObjectReference();
			// A workbench never opened in this game has no workshop data yet (the engine makes it at the first open): no budget
			// of its own to take the piece out of and nothing the recount reads, as the host's game refuses a request there.
			const bool opened = WorkshopDataOf(bench.get()) != nullptr;
			// One loose here (UnlinkedPiece.h) was never in this workshop's budget.
			const bool budgeted = opened && BenchOf(*ref) != nullptr;
			sentScraps.Note(id);
			NotifyDestroyed(bench.get(), *ref);
			Unbuild(*ref, bench.get(), budgeted);
			ref->Disable();
			if (opened) {
				RecountBench(*bench);
			}
			++hostsPiecesTaken;
			REX::INFO("WorkshopSync: the host's game scrapped (or stored) its settlement's own {:08X} (base {:08X}) at workbench {:08X}: taken out here (the workbench's scripts told, off the grids, {}the workbench, switched off)",
				id, base ? base->GetFormID() : 0, a_bench.GetFormID(), budgeted ? "the budget and " : "");
		}

		// Whether the reference that has the request's piece's ID now is that piece (SharedWorkshop::StillThat).
		bool StillPiece(const SharedWorkshop::Pending& a_pending, RE::TESObjectREFR& a_ref, std::uint32_t a_base)
		{
			const auto bench = BenchOf(a_ref);
			return SharedWorkshop::StillThat(a_pending, a_ref.GetHandle().get_handle(), a_base != 0 && BaseIdOf(a_ref) == a_base && bench && bench->GetFormID() == a_pending.bench);
		}

		bool StillPiece(const SharedWorkshop::Pending& a_pending, RE::TESObjectREFR& a_ref) { return StillPiece(a_pending, a_ref, a_pending.asked ? a_pending.asked->base : 0); }

		// A piece of ours that waited for the host is in this world no more: the server takes it off its list, and nothing is built.
		void ReportGone(const WaitingOwn::Piece& a_piece)
		{
			Protocol::WorkshopItem item;
			item.refId = a_piece.ref;
			item.op = Protocol::WorkshopOp::kScrapped;
			item.base = a_piece.base;
			item.workshop = a_piece.bench;
			std::ranges::copy(a_piece.at, item.position);
			item.scale = 1.0f;
			Push(item, a_piece.handle);
			++waitedGone;
			REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X}, which waited for the host, is gone: reported scrapped", a_piece.ref, a_piece.base, a_piece.bench);
		}

		// Our player just placed this piece: what waits on one that had its ID (scrapped before the host answered) is not about
		// it. A build of that one still kept back is not asked at all.
		void PlacedAnew(RE::TESObjectREFR& a_ref)
		{
			const auto id = a_ref.GetFormID();
			const auto handle = a_ref.GetHandle().get_handle();
			heldReplaced = 0;
			if (const auto waited = waitingOwn.Replaced(id, handle)) {
				waitingWords.erase(id);
				keptOwnPieces.erase(id);
				ReportGone(*waited);  // before the new one is asked or reported under the same ID
			}
			auto       replaced = requests.Replaced(id, handle);
			std::erase_if(heldBuilds, [&](const HeldBuild& a_held) {
				const auto pending = requests.Find(a_held.request.seq);
				if (a_held.piece != id || (pending && !pending->dropped)) {
					return false;
				}
				requests.Take(a_held.request.seq);
				heldReplaced = id;
				return true;
			});
			for (auto& [pending, key] : adoptLater) {
				if (pending.piece == id && !pending.dropped && pending.handle != 0 && pending.handle != handle) {
					pending.dropped = true;
					++replaced;
				}
			}
			if (replaced > 0) {
				REX::INFO("WorkshopSync: {:08X}, just placed here, has the ID of a piece that went before the host answered: a build of its own", id);
			}
		}

		// How a piece that waited for the host stands (SharedWorkshop::ChangedWhileWaiting).
		SharedWorkshop::KeptNow WaitedStateOf(RE::TESObjectREFR& a_ref)
		{
			std::vector<SharedWorkshop::StackedChild> onIt;
			for (const auto& child : StackChildren(a_ref)) {
				const auto id = child->GetFormID();
				onIt.push_back({ IsCopy(child.get()), waitingOwn.Find(id) != nullptr || IsPendingPiece(id) });
			}
			return SharedWorkshop::ChangedWhileWaiting(onIt) ? SharedWorkshop::KeptNow::kChanged : SharedWorkshop::KeptNow::kAsKept;
		}

		// False if it has to wait: the player holds the piece in workshop mode (the engine's drop would link it to our bench and
		// count it again), so it is adopted once put down (adoptLater, SharedFrame).
		bool Adopt(const SharedWorkshop::Pending& a_pending, const Key& a_key)
		{
			const auto                             a_piece = a_pending.piece;
			const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_piece) };
			// (A dropped build's piece is gone, and its runtime id may name another reference by now: never adopted.)
			if (a_pending.dropped || !ref || ref->IsDeleted() || IsCopy(ref.get()) || !StillPiece(a_pending, *ref)) {
				++adoptMissing;
				REX::INFO("WorkshopSync: the host built our {:08X} as its {:08X}, but ours is gone ({}): the host's copy comes on its own", a_piece, a_key.second,
					a_pending.dropped ? "scrapped, or dropped before a save, while it waited" : "or a copy already, or its ID another's");
				return true;
			}
			if (Held(*ref)) {
				return false;
			}
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.bench);
			if (a_pending.reported) {
				// Kept as ours once (no answer in time), and asked again after a link failure: the host's game made it after all.
				// (One that waited for the host stands as our player left it: WaitedStateOf.)
				switch (SharedWorkshop::OnHostsMade(a_pending.waited ? WaitedStateOf(*ref) : KeptStateOf(a_piece))) {
				case SharedWorkshop::HostsMade::kWithdraw:
					if (a_pending.waited) {
						// The server names the piece as the host's until ours is reported gone: said first, then ours again (WithdrawHosts).
						ReportRef(ref.get(), bench, Protocol::WorkshopOp::kScrapped);
					}
					WithdrawHosts(a_pending, a_key, a_pending.waited ? "it waited for the host" : "asked again after a link failure");
					return true;
				case SharedWorkshop::HostsMade::kNothing:
					REX::INFO("WorkshopSync: the host built our {:08X} as its {:08X} after we kept it as ours, and ours is gone since (scrapped or stored): the host's stands alone",
						a_piece, a_key.second);
					return true;
				case SharedWorkshop::HostsMade::kAdopt:
					break;
				}
			}
			if (a_pending.reported) {
				// Kept as ours once (no answer in time) and reported so: the host's game made it after all. Our report is withdrawn
				// (the server's book keeps the piece once, the host's; the host's copy of ours goes), while ours is still ours to report.
				ReportRef(ref.get(), bench, Protocol::WorkshopOp::kScrapped);
				keptOwnPieces.erase(a_piece);
			}
			Trace::Mark(Trace::MarkId::kWsAdopt, a_piece, a_key.second);
			Unbuild(*ref, bench, true);  // the engine's placement counted it in the budget
			// What it stands on is no longer said (UnplaceCopy does the same): as a child of a piece of ours, that piece's scrap would
			// take the copy too. What stands on it keeps its own link, until it is adopted in its turn.
			static REL::Relocation<RE::BGSKeyword**> stack{ STACK_KEYWORD };
			if (*stack && ref->GetLinkedRef(*stack)) {
				ref->SetLinkedRef(nullptr, *stack);
			}
			if (bench) {
				RecountBench(*bench);
			}
			reporter.Forget(a_piece);
			damageReporter.Forget(a_piece);
			if (const auto it = copies.find(a_key); it != copies.end()) {
				// The host's report came first and made a copy of its own at the spot (ours stood there, so it should not have:
				// WorkshopApply's OursAt), or an earlier session's: ours stands in for it, and that one goes.
				EngineWorld world;
				world.Discard(it->second);
				copies.erase(it);
			}
			auto copy = MakeCopy(ref->GetHandle(), Clock::now());
			copies.emplace(a_key, copy);
			NoteCopy(copy, a_pending.bench, a_key.first);
			BlockInteraction(*ref);
			NoteActorPiece(*ref, 0, Protocol::WorkshopOp::kScrapped);  // a turret: the host's piece now, a copy like any
			ToPlayersSide(*ref);  // ...and the workbench's scripts let go of it below
			madeHere.Add(a_piece, HandleOf(a_piece));
			++adoptedHere;
			++counts.adopted;
			// The engine's own placed event already ran Papyrus for the piece as ours, and a save would keep that for a reference
			// that is the host's now: undone as a scrap undoes it. Our own sink sees a copy by then and reports nothing.
			NotifyDestroyed(bench, *ref);
			hiddenCopies.Told(UsedIds::Of(a_piece, HandleOf(a_piece)), Clock::now());  // it stands on: a mod may take it for deleted
			REX::INFO("WorkshopSync: our {:08X} (base {:08X}) is the host's piece now: adopted as our copy of player {}'s {:08X} at workbench {:08X}", a_piece, copy.base, a_key.first,
				a_key.second, a_pending.bench);
			return true;
		}

		// A piece of ours still waiting for an answer, or a build the answer refused, is ours as before the rule: reported.
		void KeepOwn(const SharedWorkshop::Pending& a_pending)
		{
			if (a_pending.dropped) {
				return;  // gone before the save (and its runtime id may name another reference by now)
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.piece);
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.bench);
			if (ref && !StillPiece(a_pending, *ref)) {
				return;  // scrapped while it waited, and its ID another's
			}
			// stays standing for the session (PutAway.h): it is not a piece from before it. How it stands now: a late answer takes
			// it over only as it is (KeptStateOf).
			keptOwnPieces.insert_or_assign(a_pending.piece,
				ref ? SharedWorkshop::KeptAs{ TransformOf(*ref), TiedToPower(*ref), HasPowerLinks(*ref), HasStackChildren(*ref), HandleOf(a_pending.piece) } : SharedWorkshop::KeptAs{});
			if (ref && bench && !ref->IsDeleted() && !ref->IsDisabled() && ReportRef(ref, bench, Protocol::WorkshopOp::kPlaced)) {
				SettleLater(ref, bench);
			}
		}

		// How a piece kept as ours (KeepOwn) stands now: gone (scrapped, stored or taken over since), as it was kept, or made
		// more of ours since (moved, turned, wired or built on: SharedWorkshop::ChangedSinceKept).
		SharedWorkshop::KeptNow KeptStateOf(std::uint32_t a_piece)
		{
			const auto kept = keptOwnPieces.find(a_piece);
			if (kept == keptOwnPieces.end()) {
				return SharedWorkshop::KeptNow::kGone;
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_piece);
			if (!ref || !SharedWorkshop::StillThat(kept->second, HandleOf(a_piece)) || ref->IsDeleted() || ref->IsDisabled() || IsCopy(ref) || BenchOf(*ref) == nullptr) {
				return SharedWorkshop::KeptNow::kGone;
			}
			return SharedWorkshop::ChangedSinceKept(kept->second, TransformOf(*ref), TiedToPower(*ref), HasPowerLinks(*ref), HasStackChildren(*ref)) ?
			           SharedWorkshop::KeptNow::kChanged :
			           SharedWorkshop::KeptNow::kAsKept;
		}

		// The host's game made a piece for a build we kept as ours, and ours was moved, turned, wired or built on since: taken
		// over, our move would be undone, our wires left on a copy and what stands on it on a piece not ours. Ours stays ours
		// (reported again as it stands: its first report may have gone into a failed link), and the host's piece is asked to
		// go, a scrap of it as a friend asks one of a copy (no protocol change): the server keeps the piece once, ours. Refused
		// or unanswered, both stand, said (WithdrawAnswered).
		void WithdrawHosts(const SharedWorkshop::Pending& a_pending, const Key& a_hosts, const char* a_when)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.piece);
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.bench);
			if (ref && bench) {
				ReportRef(ref, bench, Protocol::WorkshopOp::kPlaced);
			}
			const auto seq = requests.OpenWithdraw(a_pending.piece, a_hosts.second, a_pending.bench, Clock::now());
			if (!seq) {
				++lateLeft;
				REX::WARN("WorkshopSync: the host built our {:08X} as its {:08X} after we kept it as ours ({}), and ours was moved, wired or built on since; too many requests wait to ask its piece to go: both stand",
					a_pending.piece, a_hosts.second, a_when);
				return;
			}
			PushShared(*requests.Find(*seq)->asked);
			++withdrawsAsked;
			REX::INFO("WorkshopSync: the host built our {:08X} as its {:08X} after we kept it as ours ({}), and ours was moved, wired or built on since: ours stays ours, the host's piece asked to go (request {})",
				a_pending.piece, a_hosts.second, a_when, *seq);
		}

		// An answer's notice. One about what the host's game lacks (kNoSuchForm) says its plugin's file: a_lacked, in our
		// numbering, 0 when the answer didn't say (or our game doesn't have it either).
		void NotifyAnswer(const char* a_notice, Protocol::WorkshopAnswer::Why a_why, std::uint32_t a_lacked)
		{
			if (a_why != Protocol::WorkshopAnswer::Why::kNoSuchForm) {
				Hud::Notify(Text::Get(a_notice));
				return;
			}
			const auto form = a_lacked != 0 ? RE::TESForm::GetFormByID(a_lacked) : nullptr;
			const auto file = form ? form->GetFile(0) : nullptr;
			Hud::Notify(Text::Format(a_notice, { { "file", file ? std::string{ file->GetFilename() } : std::string{ Text::Get("workshop.shared.a_mod") } } }));
		}

		// The answer to WithdrawHosts's scrap.
		void WithdrawAnswered(std::uint32_t a_seq, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending)
		{
			if (SharedWorkshop::Withdrawn(a_why)) {
				++withdrawn;
				REX::INFO("WorkshopSync: request {}: the host's piece made for our {:08X} is gone ({}): ours stands alone", a_seq, a_pending.withdrawFor, Protocol::Name(a_why));
				return;
			}
			++lateLeft;
			REX::WARN("WorkshopSync: request {}: the host's piece made for our {:08X} was not taken out ({}): both stand", a_seq, a_pending.withdrawFor, Protocol::Name(a_why));
		}

		// ---- A move (SharedMove) ---------------------------------------------------------------------------

		std::string PlaceText(const SharedMove::Transform& a_at)
		{
			return std::format("({:.0f}, {:.0f}, {:.0f}) heading {:.2f}", a_at.position[0], a_at.position[1], a_at.position[2], a_at.rotation[2]);
		}

		// Our copy put where it stood (or where a dev command says): its place, its angles and its 3D, as a moved piece's copy
		// is (MoveTo). A turret's too (SetPosition: its character controller). And in the cell of that spot: the engine's own drop
		// put a copy carried over a cell's border into the next cell, and one put back would else stay in it, drawn and unloaded
		// with the wrong cell.
		void PlaceCopy(RE::TESObjectREFR& a_copy, const SharedMove::Transform& a_at)
		{
			a_copy.SetLocationOnReference({ a_at.position[0], a_at.position[1], a_at.position[2] });
			a_copy.SetAngleOnReference({ a_at.rotation[0], a_at.rotation[1], a_at.rotation[2] });
			if (const auto actor = a_copy.As<RE::Actor>()) {
				actor->SetPosition({ a_at.position[0], a_at.position[1], a_at.position[2] }, true);
			}
			a_copy.Update3DPosition(true);
			CopyParts::Moved(a_copy);
			IntoItsCell(a_copy);
		}

		// The host's answer to a move, or none in time (SharedMove::JudgeMove). Applied: nothing; the host's own report of its
		// piece is what every copy follows. Refused: our copy goes back to where it stood before the grab, while it still
		// stands where our player put it (moved since, the host's report moved it: it is where the host's piece is).
		void AnsweredMove(std::uint32_t a_seq, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending, std::uint32_t a_lacked)
		{
			const auto verdict = SharedMove::JudgeMove(a_why);
			if (verdict.benchNotOwned) {
				NoteNotOwned(a_pending.bench);
			} else if (a_why == Protocol::WorkshopAnswer::Why::kApplied) {
				NoteOwned(a_pending.bench);
			}
			++(a_why == Protocol::WorkshopAnswer::Why::kApplied ? answersApplied : answersRefused);
			const auto asked = movesWaiting.extract(a_seq);
			REX::INFO("WorkshopSync: request {} (move) of our copy {:08X} at workbench {:08X}: {}", a_seq, a_pending.piece, a_pending.bench, Protocol::Name(a_why));
			if (verdict.notice) {
				NotifyAnswer(verdict.notice, a_why, a_lacked);
			}
			if (!verdict.putBack || asked.empty()) {
				return;
			}
			const RE::NiPointer<RE::TESObjectREFR> copy{ SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.piece) };
			if (!copy || copy->IsDeleted() || copy->IsDisabled() || !IsCopy(copy.get())) {
				return;  // gone meanwhile (the host's piece was scrapped, or its builder left)
			}
			if (!SharedMove::StillWhereDropped(TransformOf(*copy), asked.mapped().to)) {
				REX::INFO("WorkshopSync: our copy {:08X} moved since it was put down (the host's report): left where the host's piece is", a_pending.piece);
				return;
			}
			PlaceCopy(*copy, asked.mapped().from);
			++movesPutBack;
			REX::INFO("WorkshopSync: our copy {:08X} put back at {}: the host's game did not move its piece", a_pending.piece, PlaceText(asked.mapped().from));
		}

		// The host's answer to a repair we asked (or none in time): said on the HUD. Nothing is done to the copy either way:
		// it is mended when the host's game says its piece is whole (the damage mirror).
		void RepairAnswered(std::uint32_t a_seq, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending, std::uint32_t a_lacked)
		{
			const auto verdict = WorkshopDamage::Judge(a_why);
			const bool applied = a_why == Protocol::WorkshopAnswer::Why::kApplied;
			if (verdict.benchNotOwned) {
				NoteNotOwned(a_pending.bench);
			} else if (applied) {
				NoteOwned(a_pending.bench);
			}
			++(applied ? answersApplied : answersRefused);
			REX::INFO("WorkshopSync: request {} (repair) at workbench {:08X}: {}", a_seq, a_pending.bench, Protocol::Name(a_why));
			if (verdict.notice) {
				NotifyAnswer(verdict.notice, a_why, a_lacked);
			}
		}

		// A wire of ours the host's game refused, said with what our game shows of it (#590: a guest strung the same wire seven
		// times more after the first was strung, each refused as wired already; whether their game showed the first is the
		// question). Each end's copy, and the host's wires we hold copies of: how many, and the nearest to either end (where
		// it stands from each, drawn or not). The host's game says its half (SayWireRefused). The first few are said.
		std::uint32_t wireAnswersSaid = 0;

		void SayWireAnswer(std::uint32_t a_seq, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending)
		{
			constexpr std::uint32_t MAX_SAID = 32;
			if (a_why == Protocol::WorkshopAnswer::Why::kApplied || !a_pending.asked || wireAnswersSaid >= MAX_SAID) {
				return;
			}
			++wireAnswersSaid;
			const auto                                      host = hostId.load();
			const std::array<std::uint32_t, 2>              asked{ a_pending.asked->wireFrom, a_pending.asked->wireTo };
			std::array<RE::NiPointer<RE::TESObjectREFR>, 2> ends;
			std::string                                     endsText;
			for (std::size_t i = 0; i < asked.size(); ++i) {
				const auto it = copies.find(Key{ host, asked[i] });
				ends[i] = it != copies.end()                      ? Live(it->second) :
				          Protocol::IsShareableRef(asked[i]) ? RE::NiPointer<RE::TESObjectREFR>{ SaveGuard::LookUp<RE::TESObjectREFR>(asked[i]) } :
				                                               RE::NiPointer<RE::TESObjectREFR>{};
				endsText += std::format("{}the host's {:08X}: {}", i == 0 ? "" : ", ", asked[i],
					ends[i] ? std::format("our copy {:08X} (3D {}{})", ends[i]->GetFormID(), ends[i]->Get3D() ? "yes" : "no", ends[i]->IsDisabled() ? ", switched off" : "") :
							  std::string{ it != copies.end() ? "a copy not loaded here" : "no copy here" });
			}
			std::size_t wires = 0;
			std::string nearest = ends[0] && ends[1] ? "none" : "(an end has no copy loaded here)";
			float       best = std::numeric_limits<float>::max();
			for (const auto& [key, copy] : copies) {
				if (key.first != host || copy.base != WIRE_BASE) {
					continue;
				}
				const auto ref = Live(copy);
				if (!ref) {
					continue;
				}
				++wires;
				if (!ends[0] || !ends[1]) {
					continue;
				}
				const auto& at = ref->data.location;
				const float one = at.GetDistance(ends[0]->data.location);
				const float other = at.GetDistance(ends[1]->data.location);
				if (std::min(one, other) < best) {
					best = std::min(one, other);
					nearest = std::format("{:08X} (the host's {:08X}, {:.0f} and {:.0f} units from the ends, 3D {}{})", ref->GetFormID(), key.second, one, other,
						ref->Get3D() ? "yes" : "no", ref->IsDisabled() ? ", switched off" : "");
				}
			}
			REX::INFO("WorkshopSync: our wire (request {}) at workbench {:08X} refused ({}): {}; we hold {} loaded copies of the host's wires, the nearest to the ends {}", a_seq,
				a_pending.bench, Protocol::Name(a_why), endsText, wires, nearest);
		}

		void Answered(std::uint32_t a_seq, std::uint8_t a_op, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending, const Key& a_made)
		{
			if (a_pending.withdrawFor != 0) {
				WithdrawAnswered(a_seq, a_why, a_pending);  // no copy of ours waits on it, and no notice: the player asked nothing
				return;
			}
			// (A refusal names a piece only for what the host's game lacks: SharedWorkshop::LacksBench.)
			if (SharedWorkshop::LacksBench(a_why, a_made.second, a_pending.bench)) {
				NoteNotOwned(a_pending.bench);
			}
			if (a_op == Protocol::WorkshopRequestOp::kRepair) {
				RepairAnswered(a_seq, a_why, a_pending, a_made.second);
				return;
			}
			if (a_op == Protocol::WorkshopRequestOp::kMove) {
				AnsweredMove(a_seq, a_why, a_pending, a_made.second);  // (SharedMove) nothing of ours to adopt or keep: the copy stays a copy
				return;
			}
			if (Protocol::WorkshopRequestOp::IsSettler(a_op)) {
				SettlerAnswered(a_seq, a_op, a_why, a_pending, a_made.second);  // no piece of ours waits on it: its own verdicts (SettlerRequests::Judge)
				return;
			}
			const auto verdict = SharedWorkshop::Judge(a_op, a_why);
			if (verdict.benchNotOwned) {
				NoteNotOwned(a_pending.bench);
			} else if (a_why == Protocol::WorkshopAnswer::Why::kApplied) {
				NoteOwned(a_pending.bench);
			}
			++(a_why == Protocol::WorkshopAnswer::Why::kApplied ? answersApplied : answersRefused);
			REX::INFO("WorkshopSync: request {} ({}) at workbench {:08X}: {}{}", a_seq, Protocol::OpName(a_op), a_pending.bench, Protocol::Name(a_why),
				a_made.second == 0 ? std::string{} : a_why == Protocol::WorkshopAnswer::Why::kNoSuchForm ? std::format(" ({:08X})", a_made.second) : std::format(", the host's {:08X}", a_made.second));
			if (a_op == Protocol::WorkshopRequestOp::kWire) {
				SayWireAnswer(a_seq, a_why, a_pending);
			}
			if (verdict.notice) {
				NotifyAnswer(verdict.notice, a_why, a_made.second);
			}
			if (verdict.sound && OpenMenus::Open(OpenMenus::Menu::kWorkshop)) {
				// The store's sound, which the engine's own store plays at the box's Yes and ours skipped (AskStore): now that the
				// host's game stored the piece. Not at a press, so counted (a request is answered once: one sound a store).
				ClickWatch::Note(ClickRates::Source::kStoreSound);
				RE::UIUtils::PlayMenuSound(verdict.sound);
			}
			switch (verdict.outcome) {
			case SharedWorkshop::Outcome::kAdopt:
				if (!Adopt(a_pending, a_made)) {
					adoptLater.emplace_back(a_pending, a_made);  // held in the player's hands: once put down
					++adoptsDeferred;
				}
				break;
			case SharedWorkshop::Outcome::kKeepOwn:
				KeepOwn(a_pending);
				break;
			case SharedWorkshop::Outcome::kDrop:
				// The host's game made it and has scrapped or stored it since. No longer waiting, ours is reported scrapped as it
				// goes (OnDestroyed): a report of it as ours, if we made one, is withdrawn with it.
				++buildsGoneSince;
				keptOwnPieces.erase(a_pending.piece);
				if (a_pending.reported) {
					if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.piece); ref && !ref->IsDeleted() && !IsCopy(ref) && StillPiece(a_pending, *ref)) {
						ReportRef(ref, SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.bench), Protocol::WorkshopOp::kScrapped);
					}
				}
				if (!a_pending.dropped) {
					DropPending(a_pending, "made by the host and gone since");
				}
				break;
			case SharedWorkshop::Outcome::kNothing:
				break;
			}
		}

		// a_bench: the workbench the wire is strung at. A piece the plugins placed is the host's only where the host's game says
		// the settlement is its own (its figures are told): anywhere else it is ours, as ever.
		SharedWorkshop::WireEnd WireEndOf(std::uint32_t a_id, std::uint32_t a_bench)
		{
			if (KeyOfCopy(a_id)) {
				return SharedWorkshop::WireEnd::kCopy;
			}
			if (Protocol::IsShareableRef(a_id)) {
				std::scoped_lock n{ numbersLock };
				if (numbersHeard.Hosts(a_bench)) {
					return SharedWorkshop::WireEnd::kPlaced;
				}
			}
			return waitingOwn.Find(a_id) ? SharedWorkshop::WireEnd::kWaits : SharedWorkshop::WireEnd::kOurs;
		}

		// Whose piece a wire's end is, and what its builder's game calls it: a copy's key, or the host's for a placed piece of its
		// settlement (the same reference there). None for ours.
		std::optional<Key> EndKeyOf(std::uint32_t a_id, std::uint32_t a_bench)
		{
			if (WireEndOf(a_id, a_bench) == SharedWorkshop::WireEnd::kPlaced) {
				return Key{ hostId.load(), a_id };
			}
			return KeyOfCopy(a_id);
		}

		// A piece (or a wire) our workshop mode just placed, under the rule: true if it was taken as a request (or taken off),
		// and so is not reported as ours.
		bool HandOver(RE::TESObjectREFR* a_item, RE::TESObjectREFR* a_bench)
		{
			if (!HandsOver() || !a_item || !a_bench || IsCopy(a_item) || !IsWorkbenchAnchor(a_bench)) {
				return false;
			}
			const auto base = a_item->GetObjectReference();
			const auto baseId = BaseIdOf(*a_item);  // a templated turret's own base is made at runtime: asked for by its original
			if (!base || baseId == 0 || (baseId >> 24) == 0xFF || !WorkshopApply::Shared(true, Equipment::IsPowerArmorFrame(base)) || NoTurretActor(*a_item)) {
				return false;  // (a robot stays its builder's own, quietly)
			}
			MainThread::Assert("WorkshopSync::HandOver");
			const auto benchId = a_bench->GetFormID();
			if (const auto runner = RunnerOf(benchId); runner != 0 && runner == ourId) {
				return false;  // our own settlement, run by our game: ours, with nobody to ask
			}
			if (IsWire(base)) {
				const auto ends = EndsOf(*a_item);
				const auto from = ends.size() == 2 ? EndKeyOf(ends[0]->GetFormID(), benchId) : std::nullopt;
				const auto to = ends.size() == 2 ? EndKeyOf(ends[1]->GetFormID(), benchId) : std::nullopt;
				if (ends.size() != 2) {
					// Its ends can't be read (one of them gone already?): not a wire of ours to report, nor one to ask for.
					DetachWire(*a_item, ends, a_bench);
					Hud::Notify(Text::Get("workshop.shared.wire_refused"));
					REX::INFO("WorkshopSync: wire {:08X} taken off: {} ends found", a_item->GetFormID(), ends.size());
					return true;
				}
				// Both ends the host's pieces (the copies a friend may wire: AdmitsCopy, and what the plugins placed there): another
				// friend's copies are never asked,
				// nor two builders' pieces whose runtime ids happen to agree.
				switch (SharedWorkshop::KindOfWire(WireEndOf(ends[0]->GetFormID(), benchId), WireEndOf(ends[1]->GetFormID(), benchId), from && to && from->first == to->first && from->first == hostId.load())) {
				case SharedWorkshop::WireKind::kOwn:
					return false;
				case SharedWorkshop::WireKind::kWaits:
					DetachWire(*a_item, ends, a_bench);
					++wiresWaiting;
					Hud::Notify(Text::Get("workshop.shared.wire_waits"));
					REX::INFO("WorkshopSync: wire {:08X} from {:08X} to {:08X} taken off: an end still waits for the host's game", a_item->GetFormID(), ends[0]->GetFormID(), ends[1]->GetFormID());
					return true;
				case SharedWorkshop::WireKind::kMixed:
					DetachWire(*a_item, ends, a_bench);
					++wiresMixed;
					Hud::Notify(Text::Get("workshop.shared.wire_mixed"));
					REX::INFO("WorkshopSync: wire {:08X} from {:08X} to {:08X} taken off: one end is ours and one a friend's copy", a_item->GetFormID(), ends[0]->GetFormID(), ends[1]->GetFormID());
					return true;
				case SharedWorkshop::WireKind::kRequest:
					break;
				}
				DetachWire(*a_item, ends, a_bench);
				if (taught.IsNotOwned(benchId)) {
					Hud::Notify(Text::Get("workshop.shared.wire_refused"));
					REX::INFO("WorkshopSync: wire {:08X} between copies of the host's {:08X} and {:08X} taken off, not asked: the host's game said workbench {:08X} isn't its own",
						a_item->GetFormID(), from->second, to->second, benchId);
					return true;
				}
				const auto seq = requests.Open(Protocol::WorkshopRequestOp::kWire, 0, benchId, Clock::now());
				if (!seq) {
					Hud::Notify(Text::Get("workshop.shared.wire_refused"));
					REX::INFO("WorkshopSync: wire {:08X} between copies of the host's {:08X} and {:08X} taken off, not asked: {} requests wait already", a_item->GetFormID(),
						from->second, to->second, SharedWorkshop::MAX_PENDING);
					return true;
				}
				Protocol::WorkshopRequest request;
				request.seq = *seq;
				request.op = Protocol::WorkshopRequestOp::kWire;
				request.workshop = benchId;
				request.wireFrom = from->second;
				request.wireTo = to->second;
				PushShared(request);
				requests.Asked(*seq, request);  // asked again as it is if the link fails before its answer
				++wiresAsked;
				REX::INFO("WorkshopSync: wire {:08X} between copies of player {}'s {:08X} and {:08X} taken off and asked of the host as request {}", a_item->GetFormID(), from->first,
					from->second, to->second, *seq);
				return true;
			}
			if (waitingOwn.Find(a_item->GetFormID())) {
				return false;  // asked already, and put down somewhere else: reported, and the host's game builds it there
			}
			if (taught.IsNotOwned(benchId)) {
				return false;  // the host's game said this settlement isn't its own: ours, as before
			}
			if (IsPendingPiece(a_item->GetFormID())) {
				return true;  // asked already (its placed event after wsreport's hand-over): one request, not two
			}
			const auto seq = requests.Open(Protocol::WorkshopRequestOp::kBuild, a_item->GetFormID(), benchId, Clock::now(), a_item->GetHandle().get_handle());
			if (!seq) {
				return false;
			}
			MarkAsked(a_item->GetFormID(), Protocol::WorkshopRequestOp::kBuild);
			NoteActorPiece(*a_item, benchId, Protocol::WorkshopOp::kPlaced);  // a turret that waits for its answer is a piece, never a spawn of ours
			Protocol::WorkshopRequest request;
			request.seq = *seq;
			request.op = Protocol::WorkshopRequestOp::kBuild;
			request.workshop = benchId;
			request.base = baseId;
			if (!Protocol::IsShareableRef(a_item->GetFormID())) {
				request.target = a_item->GetFormID();  // what the server knows it by should it wait for the host (WaitingBuilds.h)
			}
			request.position = { a_item->data.location.x, a_item->data.location.y, a_item->data.location.z };
			request.rotation = { a_item->data.angle.x, a_item->data.angle.y, a_item->data.angle.z };
			request.scale = a_item->refScale / 100.0f;
			if (!Protocol::IsValid(request)) {
				return false;
			}
			// (Storage follows builds by their IDs: one whose ID a followed build had is asked at once, so what that one comes to
			// never takes this one back.)
			if (std::exchange(heldReplaced, 0) != a_item->GetFormID() && Storage::BuildPlaced(a_item->GetFormID(), benchId)) {
				// Paid from a friend's shared pile: asked of the host once the pile is known to have paid (heldBuilds).
				heldBuilds.push_back({ request, a_item->GetFormID(), Clock::now() });
				++requestsHeld;
				REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X} is request {}, kept back until the takes of its components from the shared pile are answered",
					a_item->GetFormID(), baseId, benchId, *seq);
				return true;
			}
			PushShared(request);
			requests.Asked(*seq, request);  // asked again as it is if the link fails before its answer
			++requestsSent;
			REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X} asked of the host as request {}", a_item->GetFormID(), baseId, benchId, *seq);
			return true;
		}

		// ---- What waits for the host, who is away from the settlement (WaitingOwn.h) -------------------------------

		SharedWorkshop::Pending PendingOf(const WaitingOwn::Piece& a_piece)
		{
			SharedWorkshop::Pending pending;
			pending.op = Protocol::WorkshopRequestOp::kBuild;
			pending.piece = a_piece.ref;
			pending.bench = a_piece.bench;
			pending.handle = a_piece.handle;
			pending.reported = true;
			pending.waited = true;
			pending.asked = a_piece.asked;
			if (!pending.asked) {
				pending.asked.emplace();
				pending.asked->base = a_piece.base;  // (an earlier run's: what StillPiece reads of it)
			}
			return pending;
		}

		// Nothing waits at the workbench any more: the next that does is said again.
		void WaitingSettled(std::uint32_t a_bench)
		{
			if (!waitingOwn.AnyAt(a_bench)) {
				waitingNotices.Settled(a_bench);
			}
		}

		// Destroyed here, which is reported as any piece of ours is.
		void WaitingGone(std::uint32_t a_id)
		{
			if (const auto piece = waitingOwn.TakeRef(a_id)) {
				waitingWords.erase(a_id);
				keptOwnPieces.erase(a_id);
				WaitingSettled(piece->bench);
			}
		}

		// The server's word that a request of ours waits (kWaits). A build stands as ours, reported, until the host's game makes
		// it; there is no end to that wait. Of anything else only the number is kept, for how it ends.
		void WaitsForHost(std::uint32_t a_seq, const SharedWorkshop::Pending& a_pending)
		{
			++waitsTold;
			REX::INFO("WorkshopSync: request {} ({}) at workbench {:08X} waits: the host isn't near the settlement", a_seq, Protocol::OpName(a_pending.op), a_pending.bench);
			if (a_pending.op != Protocol::WorkshopRequestOp::kBuild) {
				waitingEdits.insert_or_assign(a_seq, a_pending);
				if (a_pending.withdrawFor == 0) {
					Hud::Notify(Text::Get("workshop.shared.edit_waits"));
				}
				return;
			}
			const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.piece) };
			const bool                             stands = ref && !ref->IsDeleted() && !ref->IsDisabled() && !IsCopy(ref.get());
			WaitingOwn::Piece                      piece{ a_pending.piece, a_pending.bench, a_pending.asked ? a_pending.asked->base : 0, a_pending.handle, a_seq, a_pending.asked };
			if (a_pending.asked) {
				piece.at = a_pending.asked->position;
			}
			if (a_pending.dropped || (ref && !StillPiece(a_pending, *ref)) || (ref && !stands)) {
				if (!stands) {
					ReportGone(piece);  // (its ID another's by now: that one's own request or report ends the wait)
				}
				return;
			}
			waitingOwn.Keep(piece);
			KeepOwn(a_pending);
			if (waitingNotices.SayWaits(a_pending.bench)) {
				Hud::Notify(Text::Get("workshop.shared.waits"));
			}
		}

		// The end of a build's wait, by its number. Made, or scrapped by another friend: done to our piece once it is here
		// (WaitingFrame). Refused: it stays ours for good.
		void WaitingAnswered(const Protocol::WorkshopAnswer& a_answer, const WaitingOwn::Piece& a_piece)
		{
			if (WaitingOwn::StillWaits(a_answer.why)) {
				return;  // (asked again after a link failure)
			}
			REX::INFO("WorkshopSync: request {} (build) at workbench {:08X}, which waited for the host: {}", a_answer.seq, a_piece.bench, Protocol::Name(a_answer.why));
			if (const auto state = WaitingOwn::WordOf(a_answer.why)) {
				// Where it stands now is where it was built: our player's moves of it were told (one since is put back: ActOnWord).
				Protocol::WaitingPiece word{ a_piece.ref, *state, a_piece.bench, a_piece.base, a_piece.at, a_piece.asked ? a_piece.asked->rotation : std::array<float, 3>{}, a_answer.refId };
				if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_piece.ref); ref && !ref->IsDeleted() && !Held(*ref)) {
					const auto at = TransformOf(*ref);
					word.position = std::to_array(at.position);
					word.rotation = std::to_array(at.rotation);
				}
				waitingWords.insert_or_assign(a_piece.ref, WaitingWord{ word, a_answer.playerId });
				return;
			}
			const auto bench = a_piece.bench;
			waitingOwn.TakeRef(a_piece.ref);  // (a_piece is the caller's own)
			WaitingSettled(bench);
			++answersRefused;
			const auto verdict = SharedWorkshop::Judge(Protocol::WorkshopRequestOp::kBuild, a_answer.why);
			if (verdict.benchNotOwned || SharedWorkshop::LacksBench(a_answer.why, a_answer.refId, bench)) {
				NoteNotOwned(bench);
			}
			if (verdict.notice) {
				NotifyAnswer(verdict.notice, a_answer.why, a_answer.refId);
			}
		}

		// ...and an edit's or a wire's. Quiet: the player asked long ago, and what came of it is seen on the piece. A move refused
		// says why the copy goes back.
		void WaitingEditAnswered(const Protocol::WorkshopAnswer& a_answer)
		{
			if (WaitingOwn::StillWaits(a_answer.why)) {
				return;
			}
			const auto pending = std::move(waitingEdits.extract(a_answer.seq).mapped());
			if (pending.withdrawFor != 0) {
				WithdrawAnswered(a_answer.seq, a_answer.why, pending);
				return;
			}
			if (pending.op == Protocol::WorkshopRequestOp::kMove) {
				AnsweredMove(a_answer.seq, a_answer.why, pending, a_answer.refId);
				return;
			}
			++(a_answer.why == Protocol::WorkshopAnswer::Why::kApplied ? answersApplied : answersRefused);
			REX::INFO("WorkshopSync: request {} ({}) at workbench {:08X}, which waited for the host: {}", a_answer.seq, Protocol::OpName(pending.op), pending.bench, Protocol::Name(a_answer.why));
		}

		// Whether our world has the piece, as the audit judges it.
		WorkshopAudit::Seen LookFor(const Protocol::WorkshopItem& a_item)
		{
			std::scoped_lock l{ auditLock };
			AuditEngine      engine;
			return engine.Look(a_item);
		}

		// The server's word of a piece, done to ours (WaitingOwn::OnWord). False: not yet (not loaded here, in the player's
		// hands, or its own request not answered).
		bool ActOnWord(const WaitingWord& a_word)
		{
			const auto& word = a_word.piece;
			if (IsPendingPiece(word.refId)) {
				return false;
			}
			const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(word.refId) };
			WaitingOwn::Piece                      piece{ word.refId, word.workshop, word.base, 0, 0, std::nullopt, word.position };
			WaitingOwn::Found                      found;
			if (ref && !ref->IsDeleted() && !ref->IsDisabled()) {
				const auto linked = BenchOf(*ref);
				found = { true, IsCopy(ref.get()), BaseIdOf(*ref), linked ? linked->GetFormID() : 0, TransformOf(*ref) };
				piece.handle = ref->GetHandle().get_handle();
				piece.at = std::to_array(found.at.position);
			} else {
				Protocol::WorkshopItem item;
				item.refId = word.refId;
				item.base = word.base;
				item.workshop = word.workshop;
				std::ranges::copy(word.position, item.position);
				if (!waitingAbsent.Gone(word.refId, ref ? WorkshopAudit::Seen::kGone : LookFor(item), auditClock)) {
					return false;
				}
			}
			const auto known = waitingOwn.Find(word.refId);
			if (known) {
				piece.seq = known->seq;
				piece.asked = known->asked;
			}
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(word.workshop);
			switch (WaitingOwn::OnWord(word, found, known != nullptr)) {
			case WaitingOwn::Do::kNothing:
				return true;
			case WaitingOwn::Do::kKeep:
			case WaitingOwn::Do::kMove:  // (only our own player moves it, and their report is on its way: where it stands is right)
				if (!known) {
					waitingOwn.Keep(piece);
				}
				if (!keptOwnPieces.contains(word.refId)) {
					KeepOwn(PendingOf(piece));  // (recognised is not reported yet, nor kept from being put away)
				}
				return true;
			case WaitingOwn::Do::kAdopt:
			{
				// Moved by our player after the host's game made it: the host's stands where it was made, or where its report has
				// put the copy that ours takes the place of.
				const Key hosts{ a_word.host, word.made };
				auto      place = found.at;
				std::ranges::copy(word.position, place.position);
				std::ranges::copy(word.rotation, place.rotation);
				if (const auto it = copies.find(hosts); it != copies.end()) {
					if (const auto copy = Live(it->second, true)) {
						place = TransformOf(*copy);
					}
				}
				if (!Adopt(PendingOf(piece), hosts)) {
					return false;
				}
				if (IsCopy(ref.get())) {
					++waitedAdopted;
					if (!WorkshopMove::Same(TransformOf(*ref), place)) {
						PlaceCopy(*ref, place);
						REX::INFO("WorkshopSync: our copy {:08X} put where the host's piece stands: {}", word.refId, PlaceText(place));
					}
				}
				waitingOwn.TakeRef(word.refId);
				WaitingSettled(word.workshop);
				return true;
			}
			case WaitingOwn::Do::kRemove:
				if (Held(*ref)) {
					return false;
				}
				REX::INFO("WorkshopSync: our {:08X} at workbench {:08X}, which waited for the host, was scrapped by another friend: it goes", word.refId, word.workshop);
				waitingOwn.TakeRef(word.refId);
				WaitingSettled(word.workshop);
				keptOwnPieces.erase(word.refId);
				ReportRef(ref.get(), bench, Protocol::WorkshopOp::kScrapped);
				DropPending(PendingOf(piece), "scrapped by another friend");
				if (bench) {
					RecountBench(*bench);
				}
				++waitedRemoved;
				return true;
			case WaitingOwn::Do::kSayGone:
				waitingOwn.TakeRef(word.refId);
				WaitingSettled(word.workshop);
				keptOwnPieces.erase(word.refId);
				ReportGone(piece);
				return true;
			}
			return true;
		}

		// All of the server's words whose pieces are here, before any is acted on (WaitingOwn::Recognise). No report: a book entry each.
		void RecogniseWaiting()
		{
			std::vector<Protocol::WaitingPiece> named;
			named.reserve(waitingWords.size());
			for (const auto& [id, word] : waitingWords) {
				named.push_back(word.piece);
			}
			WaitingOwn::Recognise(waitingOwn, named, [](const Protocol::WaitingPiece& a_word) -> std::optional<std::pair<WaitingOwn::Found, std::uint32_t>> {
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_word.refId) };
				if (!ref || ref->IsDeleted() || ref->IsDisabled() || Held(*ref)) {
					return std::nullopt;
				}
				const auto linked = BenchOf(*ref);
				return std::pair{ WaitingOwn::Found{ true, IsCopy(ref.get()), BaseIdOf(*ref), linked ? linked->GetFormID() : 0, TransformOf(*ref) }, ref->GetHandle().get_handle() };
			});
		}

		// Some of the server's words and of the pieces that wait, looked at in turn while the world is settled.
		void WaitingFrame(Clock::time_point a_now)
		{
			if (a_now < nextWaitingLook || (waitingWords.empty() && waitingAgain.empty() && waitingOwn.Size() == 0) || !AuditSettled()) {
				return;
			}
			nextWaitingLook = a_now + WAITING_LOOK_EVERY;
			const auto asks = (std::min)(waitingAgain.size(), WAITING_PER_LOOK);
			for (std::size_t i = 0; i < asks; ++i) {
				if (waitingOwn.FindNumber(waitingAgain[i].seq)) {
					PushShared(waitingAgain[i]);
					++requestsResent;
				}
			}
			waitingAgain.erase(waitingAgain.begin(), waitingAgain.begin() + static_cast<std::ptrdiff_t>(asks));
			RecogniseWaiting();
			std::vector<std::uint32_t> words;
			for (auto it = waitingWords.lower_bound(waitingWordCursor); it != waitingWords.end() && words.size() < WAITING_PER_LOOK; ++it) {
				words.push_back(it->first);
			}
			waitingWordCursor = words.size() < WAITING_PER_LOOK ? 0 : words.back() + 1;
			for (const auto id : words) {
				// (What is done to one may end another's wait: looked up again, and a copy of it used.)
				if (const auto it = waitingWords.find(id); it != waitingWords.end()) {
					if (const auto word = it->second; ActOnWord(word)) {
						waitingWords.erase(id);
					}
				}
			}
			for (const auto& piece : waitingOwn.Some(waitingCursor, WAITING_PER_LOOK)) {
				if (waitingWords.contains(piece.ref) || !waitingOwn.Find(piece.ref)) {
					continue;
				}
				Protocol::WorkshopItem item;
				item.refId = piece.ref;
				item.base = piece.base;
				item.workshop = piece.bench;
				std::ranges::copy(piece.at, item.position);
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(piece.ref) };
				const auto                             seen = ref && ref->IsDisabled() ? WorkshopAudit::Seen::kGone : LookFor(item);
				if (seen == WorkshopAudit::Seen::kStands && ref) {
					const auto at = TransformOf(*ref);
					waitingOwn.Seen(piece.ref, std::to_array(at.position), ref->GetHandle().get_handle());
				}
				if (waitingAbsent.Gone(piece.ref, seen, auditClock)) {
					// Gone with what it stood on, which the game tells nobody of.
					waitingOwn.TakeRef(piece.ref);
					WaitingSettled(piece.bench);
					keptOwnPieces.erase(piece.ref);
					ReportGone(piece);
				}
			}
		}

		// The link went, or the world: the server names what waits in this world again once it knows whose world it is.
		void ForgetWaitingWords()
		{
			waitingWords.clear();
			waitingEdits.clear();
			waitingAgain.clear();
			waitingAbsent.Clear();
		}

		void ForgetWaiting()  // the session is over, or another
		{
			ForgetWaitingWords();
			waitingOwn.Clear();
			waitingNotices.Clear();
		}

		// A build kept back goes to the host now (its components were paid, or the wait for that is over), from where the
		// piece stands now. Gone meanwhile (the player scrapped or stored it while it waited): nothing is asked.
		void SendHeld(HeldBuild& a_held, const char* a_why)
		{
			const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_held.piece) };
			auto&                                  request = a_held.request;
			const auto                             pending = requests.Find(request.seq);
			if (!ref || ref->IsDeleted() || IsCopy(ref.get()) || !pending || pending->dropped || !StillPiece(*pending, *ref, request.base) ||
				!requests.Sent(request.seq, Clock::now())) {
				requests.Take(request.seq);
				REX::INFO("WorkshopSync: request {} for our {:08X}, kept back, is not asked: the piece is gone", request.seq, a_held.piece);
				return;
			}
			auto moved = request;
			moved.position = { ref->data.location.x, ref->data.location.y, ref->data.location.z };
			moved.rotation = { ref->data.angle.x, ref->data.angle.y, ref->data.angle.z };
			moved.scale = ref->refScale / 100.0f;
			const auto& sent = Protocol::IsValid(moved) ? moved : request;
			PushShared(sent);
			requests.Asked(request.seq, sent);
			++requestsSent;
			REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X} asked of the host as request {} ({})", a_held.piece, request.base, request.workshop, request.seq, a_why);
		}

		// The build Storage followed stands: asked of the host now.
		void SettleHeld(std::uint32_t a_piece)
		{
			const auto it = std::ranges::find(heldBuilds, a_piece, &HeldBuild::piece);
			if (it == heldBuilds.end()) {
				return;
			}
			auto held = std::move(*it);
			heldBuilds.erase(it);
			SendHeld(held, "its components are settled");
		}

		// The builds kept back longer than HELD_BUILD_WAIT (or all of them) go to the host as they are.
		void ReleaseHeld(Clock::time_point a_now, bool a_all, const char* a_why)
		{
			for (std::size_t i = 0; i < heldBuilds.size();) {
				if (!a_all && a_now - heldBuilds[i].since < HELD_BUILD_WAIT) {
					++i;
					continue;
				}
				auto held = std::move(heldBuilds[i]);
				heldBuilds.erase(heldBuilds.begin() + static_cast<std::ptrdiff_t>(i));
				SendHeld(held, a_why);
			}
		}

		// A copy of the host's piece the player confirmed to scrap (the engine's own confirmation said Yes): asked of the host as
		// a numbered request, never scrapped here (the host's scrap of its piece comes back as its scrapped report, which takes
		// the copy away). On the main thread (the confirmation's callback). A copy that can't be asked for stands as it was.
		void AskScrap(RE::TESObjectREFR& a_copy)
		{
			MainThread::Assert("WorkshopSync::AskScrap");
			const auto id = a_copy.GetFormID();
			const auto key = KeyOfCopy(id);
			const auto benchId = BenchOfCopy(a_copy);
			if (IsPendingPiece(id)) {
				Hud::Notify(Text::Get("workshop.shared.scrap_pending"));
				return;
			}
			if (!HandsOver() || !EditAllowed() || !key || benchId == 0 || taught.IsNotOwned(benchId)) {
				Hud::Notify(Text::Get("workshop.shared.scrap_refused"));
				REX::INFO("WorkshopSync: the scrap of our copy {:08X} not asked ({})", id, WhyNotAdmitted(a_copy));
				return;
			}
			const auto seq = requests.Open(Protocol::WorkshopRequestOp::kScrap, id, benchId, Clock::now(), HandleOf(id));
			if (!seq) {
				Hud::Notify(Text::Get("workshop.shared.scrap_refused"));
				return;
			}
			MarkAsked(id, Protocol::WorkshopRequestOp::kScrap);
			Protocol::WorkshopRequest request;
			request.seq = *seq;
			request.op = Protocol::WorkshopRequestOp::kScrap;
			request.workshop = benchId;
			request.target = key->second;
			PushShared(request);
			requests.Asked(*seq, request, sessionWords.Of(key->first, key->second));  // asked again if the link fails before its answer
			scrapsAsked.fetch_add(1);
			REX::INFO("WorkshopSync: the scrap of our copy {:08X} of player {}'s {:08X} at workbench {:08X} asked of the host as request {} (nothing scrapped here)", id, key->first,
				key->second, benchId, *seq);
		}

		// ---- The settlement's own pieces, in a friend's workshop mode (phase 2j) -----------------------------------
		//
		// A piece the game's data placed that is linked to a settlement's workbench as one of its workshop items (Sanctuary's
		// crops, a bed, a pump: every game has it under the same form id) is no copy, so the keys leave it to the engine. At a
		// settlement the host's game runs it is the host's to scrap or store all the same: scrapped or stored by the friend's
		// own engine, its yield would be the friend's, the stored piece would enter the friend's own stored list (and save),
		// and the host's world would keep it or lose it by another road. So the confirmation's Yes (and the store box's) asks
		// the host instead, naming the piece by its form id (SharedWorkshop::OnWorldAccept): the host's game serves it as it
		// serves a copy's (it finds its own reference under that id, linked to its workbench), its scrapped report takes the
		// piece out here (TakeOutHostsPiece), and nothing is scrapped, stored or paid in this game. Only where the host's game
		// is known to run the settlement (HostRunsBench); anywhere else the engine's own way, as before the rule.

		// Defined with the host's settlements below.
		bool HostRunsBench(std::uint32_t a_bench);
		UnlinkedPiece::Take LooseTarget(RE::TESObjectREFR& a_target, RE::TESObjectREFR* a_bench);

		// What the reference is to that rule, as it is now, and the workbench it is linked to (0: none). The main thread.
		SharedWorkshop::WorldPiece WorldPieceOf(RE::TESObjectREFR& a_ref, std::uint32_t& a_bench)
		{
			MainThread::Assert("WorkshopSync::WorldPieceOf");
			SharedWorkshop::WorldPiece piece;
			a_bench = 0;
			const auto id = a_ref.GetFormID();
			piece.plugin = Protocol::IsShareableRef(id) && !a_ref.As<RE::Actor>();
			if (!piece.plugin) {
				return piece;
			}
			auto bench = BenchOf(a_ref);
			piece.linked = bench && bench != &a_ref && IsWorkbenchAnchor(bench);
			if (!bench && HasScripts(&a_ref)) {
				// Linked to none, with a script: the workbench workshop mode is open at, if the host's game would take it in there.
				bench = SaveGuard::LookUp<RE::TESObjectREFR>(OpenBench());
				piece.loose = LooseTarget(a_ref, bench) == UnlinkedPiece::Take::kTakeIn;
			}
			if (!piece.linked && !piece.loose) {
				return piece;
			}
			a_bench = bench->GetFormID();
			piece.handsOver = HandsOver();
			piece.hostRuns = piece.handsOver && HostRunsBench(a_bench);
			piece.editAllowed = EditAllowed();
			piece.wire = IsWire(a_ref.GetObjectReference());
			piece.pending = IsPendingPiece(id);
			return piece;
		}

		// The settlement's own piece the player confirmed to scrap or store: asked of the host as a numbered request that names
		// the piece itself, never done here. The answer says the rest (Answered: the store's sound, a refusal's notice), and the
		// host's scrapped report takes the piece out. The main thread (the confirmation's and the box's callbacks).
		void AskWorld(std::uint8_t a_op, RE::TESObjectREFR& a_ref, std::uint32_t a_bench)
		{
			MainThread::Assert("WorkshopSync::AskWorld");
			const bool store = a_op == Protocol::WorkshopRequestOp::kStore;
			const auto id = a_ref.GetFormID();
			const auto base = a_ref.GetObjectReference();
			const auto seq = requests.Open(a_op, id, a_bench, Clock::now(), HandleOf(id));
			if (!seq) {
				(store ? storesRefused : scrapsRefused).fetch_add(1);
				Hud::Notify(Text::Get(store ? "workshop.shared.store_refused" : "workshop.shared.scrap_refused"));
				REX::INFO("WorkshopSync: the {} of the settlement's own {:08X} at workbench {:08X} not asked: too many requests wait for the host's answer", store ? "store" : "scrap", id, a_bench);
				return;
			}
			MarkAsked(id, a_op);
			Protocol::WorkshopRequest request;
			request.seq = *seq;
			request.op = a_op;
			request.workshop = a_bench;
			request.target = id;
			PushShared(request);
			requests.Asked(*seq, request, sessionWords.Of(0, id));  // asked again if the link fails before its answer
			(store ? storesAsked : scrapsAsked).fetch_add(1);
			worldAsked.fetch_add(1);
			REX::INFO("WorkshopSync: the {} of the settlement's own {:08X} (base {:08X}) at workbench {:08X} asked of the host as request {} (nothing {} here)", store ? "store" : "scrap", id,
				base ? base->GetFormID() : 0, a_bench, *seq, store ? "stored" : "scrapped");
		}

		// The confirmation's Yes (a_store false) or the store box's (true) on a reference that is no copy: true if the rule
		// took it (asked of the host, or refused with a notice), false for the engine's own way.
		bool WorldAccept(RE::TESObjectREFR& a_ref, bool a_store)
		{
			std::uint32_t bench = 0;
			const auto    id = a_ref.GetFormID();
			auto&         refused = a_store ? storesRefused : scrapsRefused;
			const char*   what = a_store ? "store" : "scrap";
			switch (SharedWorkshop::OnWorldAccept(WorldPieceOf(a_ref, bench))) {
			case SharedWorkshop::WorldAccept::kEngine:
				return false;
			case SharedWorkshop::WorldAccept::kAsk:
				AskWorld(a_store ? Protocol::WorkshopRequestOp::kStore : Protocol::WorkshopRequestOp::kScrap, a_ref, bench);
				return true;
			case SharedWorkshop::WorldAccept::kRefuseEditOff:
				refused.fetch_add(1);
				REX::INFO("WorkshopSync: the {} of the settlement's own {:08X} at workbench {:08X} refused: the host's bSharedWorkshopEdit is off", what, id, bench);
				Hud::Notify(Text::Get("workshop.shared.edit_off"));
				return true;
			case SharedWorkshop::WorldAccept::kRefuseWire:
				refused.fetch_add(1);
				REX::INFO("WorkshopSync: the {} of the settlement's own {:08X} at workbench {:08X} refused: a wire (not served)", what, id, bench);
				Hud::Notify(Text::Get(a_store ? "workshop.shared.wire_no_store" : "workshop.shared.wire_no_scrap"));
				return true;
			case SharedWorkshop::WorldAccept::kRefusePending:
				refused.fetch_add(1);
				Hud::Notify(Text::Get(PendingNoticeOf(id)));
				return true;
			}
			return false;
		}

		// Workshop::RequestScrapCallback::OnAccept's call of Workshop::ScrapReference (SCRAP_ACCEPT_CALL), in both games. The
		// confirmation is modal and may have stood open a long while since the key: the reference is judged as it is now
		// (SharedWorkshop::OnScrapAccept). One disabled or deleted meanwhile (the host's: a friend's request scrapped it first;
		// the friend's copy: the host's scrapped report took it, which forgets the copy but leaves the handle resolving) is never
		// given to the engine's scrap (the host would yield twice; the friend would put the rewards into its bench from nothing
		// and delete a copy outside the plugin's bookkeeping). A copy, or a reference that was one (the block-interaction
		// keyword every copy keeps, the copy sets, the graveyard), is asked of the host while it is still admitted, else refused
		// with a notice. Anything else is the player's own piece: scrapped as ever. The main thread (the menu's callback).
		void ScrapAcceptHook(RE::Workshop::ContextData& a_context, RE::NiPointer<RE::TESObjectREFR>& a_ref, RE::BSTArray<RE::BSTTuple<RE::TESBoundObject*, std::uint32_t>>* a_rewards)
		{
			if (a_ref) {
				MainThread::Assert("WorkshopSync::ScrapAcceptHook");
				const auto id = a_ref->GetFormID();
				const bool gone = a_ref->IsDisabled() || a_ref->IsDeleted();
				const bool copy = Blocked(*a_ref) || IsCopy(a_ref.get()) || InGraveyard(a_ref.get());
				switch (SharedWorkshop::OnScrapAccept(gone, copy, AdmitsCopy(*a_ref))) {
				case SharedWorkshop::ScrapAccept::kRefuseGone:
					scrapsRefused.fetch_add(1);
					REX::INFO("WorkshopSync: the scrap confirmation's Yes on {:08X} refused: {} already (copy={}); nothing scrapped", id, a_ref->IsDeleted() ? "deleted" : "disabled", copy);
					Hud::Notify(Text::Get("workshop.shared.scrap_gone"));
					return;
				case SharedWorkshop::ScrapAccept::kRefuseCopy:
					scrapsRefused.fetch_add(1);
					REX::INFO("WorkshopSync: the scrap confirmation's Yes on copy {:08X} refused: no longer admitted ({}, hostGone={}); nothing scrapped", id, WhyNotAdmitted(*a_ref), hostGone);
					Hud::Notify(Text::Get("workshop.shared.scrap_refused"));
					return;
				case SharedWorkshop::ScrapAccept::kAsk:
					AskScrap(*a_ref);
					return;
				case SharedWorkshop::ScrapAccept::kEngine:
					if (WorldAccept(*a_ref, false)) {
						return;  // the settlement's own piece at a settlement the host's game runs: asked of the host, or refused
					}
					break;
				}
			}
			if (a_ref) {
				Storage::OwnScrap();  // its yield goes into the workbench: a piece placed in the same moment is not judged
			}
			originalScrapReference(a_context, a_ref, a_rewards);
		}

		// A copy of the host's piece the player confirmed to store (the engine's own yes/no box said Yes): asked of the host as a
		// numbered request, never stored here (nothing enters our own stored list; the host's store of its piece comes back as
		// its destroyed report, which takes the copy away). On the main thread (the box's callback). The store's sound is the
		// engine's, played inside the call we skip: it is played when the host's answer says the piece was stored (Answered),
		// not here, so a store the host refuses makes no sound. A copy that can't be asked for stands as it was.
		void AskStore(RE::TESObjectREFR& a_copy)
		{
			MainThread::Assert("WorkshopSync::AskStore");
			const auto id = a_copy.GetFormID();
			const auto key = KeyOfCopy(id);
			const auto benchId = BenchOfCopy(a_copy);
			if (IsPendingPiece(id)) {
				Hud::Notify(Text::Get(PendingNoticeOf(id)));
				return;
			}
			if (!HandsOver() || !EditAllowed() || !key || benchId == 0 || taught.IsNotOwned(benchId)) {
				Hud::Notify(Text::Get("workshop.shared.store_refused"));
				REX::INFO("WorkshopSync: the store of our copy {:08X} not asked ({})", id, WhyNotAdmitted(a_copy));
				return;
			}
			const auto seq = requests.Open(Protocol::WorkshopRequestOp::kStore, id, benchId, Clock::now(), HandleOf(id));
			if (!seq) {
				Hud::Notify(Text::Get("workshop.shared.store_refused"));
				return;
			}
			MarkAsked(id, Protocol::WorkshopRequestOp::kStore);
			Protocol::WorkshopRequest request;
			request.seq = *seq;
			request.op = Protocol::WorkshopRequestOp::kStore;
			request.workshop = benchId;
			request.target = key->second;
			PushShared(request);
			requests.Asked(*seq, request, sessionWords.Of(key->first, key->second));  // asked again if the link fails before its answer
			storesAsked.fetch_add(1);
			REX::INFO("WorkshopSync: the store of our copy {:08X} of player {}'s {:08X} at workbench {:08X} asked of the host as request {} (nothing stored here)", id, key->first,
				key->second, benchId, *seq);
		}

		// Where our player put the host's copy down is asked of the host: the request names the host's piece and the copy's
		// place and angles now. The request's number, or none (too many wait: the caller puts the copy back).
		std::optional<std::uint32_t> AskMove(RE::TESObjectREFR& a_copy, const Key& a_key, std::uint32_t a_bench, const SharedMove::Transform& a_from, const SharedMove::Transform& a_to)
		{
			MainThread::Assert("WorkshopSync::AskMove");
			const auto id = a_copy.GetFormID();
			const auto seq = requests.Open(Protocol::WorkshopRequestOp::kMove, id, a_bench, Clock::now(), HandleOf(id));
			if (!seq) {
				return std::nullopt;
			}
			MarkAsked(id, Protocol::WorkshopRequestOp::kMove);
			Protocol::WorkshopRequest request;
			request.seq = *seq;
			request.op = Protocol::WorkshopRequestOp::kMove;
			request.workshop = a_bench;
			request.target = a_key.second;
			std::copy(std::begin(a_to.position), std::end(a_to.position), request.position.begin());
			std::copy(std::begin(a_to.rotation), std::end(a_to.rotation), request.rotation.begin());
			movesWaiting[*seq] = MoveAsked{ a_from, a_to };
			PushShared(request);
			requests.Asked(*seq, request, sessionWords.Of(a_key.first, a_key.second));  // asked again if the link fails before its answer
			++movesAsked;
			REX::INFO("WorkshopSync: the move of our copy {:08X} of player {}'s {:08X} at workbench {:08X} from {} to {} asked of the host as request {}", id, a_key.first, a_key.second, a_bench,
				PlaceText(a_from), PlaceText(a_to), *seq);
			return seq;
		}

		// What the engine's drop (or its cancel) of a grabbed piece did for our copy in this game, undone: off the workbench it
		// linked the copy to and off whatever grid it put it on (never the budget: a moved piece's drop counts none), its own
		// stack link cleared, the workbench counted again without it, out of workshop mode's reach again, and, a_placed, the
		// placed event the drop sent told as a scrap to the workbench's scripts (as an adopted piece's is). The copy is a copy
		// again, as it was before the grab.
		void UnplaceCopy(RE::TESObjectREFR& a_copy, std::uint32_t a_bench, bool a_placed)
		{
			static REL::Relocation<RE::BGSKeyword**> stack{ STACK_KEYWORD };
			const auto                               linked = BenchOf(a_copy);
			const auto                               bench = linked ? linked : SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
			Unbuild(a_copy, bench, false);
			if (*stack && a_copy.GetLinkedRef(*stack)) {
				a_copy.SetLinkedRef(nullptr, *stack);  // it stands on nothing of ours
			}
			if (bench) {
				RecountBench(*bench);
			}
			BlockInteraction(a_copy);
			madeHere.Add(a_copy.GetFormID(), a_copy.GetHandle().get_handle());  // the stray audit nets a grid that names it after all
			if (a_placed) {
				NotifyDestroyed(bench, a_copy);
				hiddenCopies.Told(UsedIds::Of(a_copy.GetFormID(), a_copy.GetHandle().get_handle()), Clock::now());
			}
		}

		// The reports kept while the copy was held, applied now (oldest first), as they would have been.
		void ReleaseHeldBack()
		{
			const auto kept = std::exchange(heldBack, {});
			for (const auto& [key, item] : kept) {
				ApplyNow(key, item);
			}
		}

		// The engine let go of the copy our player held (a drop, a cancel, workshop mode closed): the copy is taken off
		// whatever the drop tied it into, and what happens next is SharedMove::OnDrop's: it stands where it stood (nothing
		// sent), it stands elsewhere (asked of the host), or it stands elsewhere and nothing may be asked (put back). A report
		// of the host's piece that came while it was held wins over our player's move: the copy goes back, the reports are
		// applied, and nothing is asked.
		void GrabLetGo(const SharedMove::Grab::Result& a_grab, bool a_placed)
		{
			const bool                             placed = a_placed;
			const RE::NiPointer<RE::TESObjectREFR> copy{ SaveGuard::LookUp<RE::TESObjectREFR>(a_grab.copy) };
			const auto                             key = KeyOfCopy(a_grab.copy);
			if (!copy || copy->IsDeleted() || !key) {
				REX::WARN("WorkshopSync: our copy {:08X} went while our player held it: nothing asked", a_grab.copy);
				ReleaseHeldBack();
				return;
			}
			UnplaceCopy(*copy, a_grab.bench, placed);
			const auto to = TransformOf(*copy);
			const bool cellReady = CellReadyFor(*copy, to);
			const bool overtaken = !heldBack.empty();
			const bool mayAsk = !overtaken && cellReady && !copy->IsDisabled() && HandsOver() && EditAllowed() && a_grab.bench != 0 && !taught.IsNotOwned(a_grab.bench) &&
			                    !IsPendingPiece(a_grab.copy);
			auto what = SharedMove::OnDrop(a_grab.from, to, mayAsk);
			if (what == SharedMove::Drop::kAsk && !AskMove(*copy, *key, a_grab.bench, a_grab.from, to)) {
				what = SharedMove::Drop::kPutBack;  // too many requests wait
			}
			switch (what) {
			case SharedMove::Drop::kLeave:
				++movesLeft;
				REX::INFO("WorkshopSync: our copy {:08X} let go where it stood: nothing asked (placed event {})", a_grab.copy, placed ? "undone" : "not seen");
				break;
			case SharedMove::Drop::kAsk:
				// The engine's drop put the copy into the cell it was dropped in, all but a turret's (it skips actors). The host's
				// report finds the copy where the host's piece is and moves nothing, so its cell is put right here.
				IntoItsCell(*copy);
				break;
			case SharedMove::Drop::kPutBack:
				PlaceCopy(*copy, a_grab.from);
				++movesPutBack;
				Hud::Notify(Text::Get(!cellReady && !overtaken ? "workshop.shared.move_out_of_reach" : "workshop.shared.move_refused"));
				REX::INFO("WorkshopSync: our copy {:08X} put back at {} without asking (the host's report came meanwhile={} cellReady={} edit={} handsOver={} pending={})", a_grab.copy,
					PlaceText(a_grab.from), overtaken, cellReady, EditAllowed(), HandsOver(), IsPendingPiece(a_grab.copy));
				break;
			}
			ReleaseHeldBack();
		}

		// Once a frame: whether the engine holds the copy the grab key admitted (SharedMove::Grab).
		void GrabFrame(Clock::time_point a_now)
		{
			const auto id = GrabbedCopy();
			if (id == 0) {
				return;
			}
			const RE::NiPointer<RE::TESObjectREFR> copy{ SaveGuard::LookUp<RE::TESObjectREFR>(id) };
			const bool                             held = copy && !copy->IsDeleted() && Held(*copy);
			SharedMove::Grab::Result               result;
			bool                                   placed = false;
			{
				std::scoped_lock l{ grabLock };  // (only the main thread clears it: the copy is still the one read above)
				result = grab.Frame(held, a_now);
				if (result.event == SharedMove::Grab::Event::kNeverTaken || result.event == SharedMove::Grab::Event::kLetGo) {
					// The grab ended: its placed event is taken with it, under the lock, before the UI's thread can admit the
					// next grab (whose Admit clears the flag for its own copy).
					placed = grabPlaced.exchange(false);
				}
			}
			switch (result.event) {
			case SharedMove::Grab::Event::kNothing:
				break;
			case SharedMove::Grab::Event::kTaken:
				REX::INFO("WorkshopSync: our player holds our copy {:08X} (it stood at {})", result.copy, PlaceText(result.from));
				break;
			case SharedMove::Grab::Event::kNeverTaken:
				REX::INFO("WorkshopSync: the engine did not pick our copy {:08X} up after all: nothing to undo", result.copy);
				ReleaseHeldBack();
				break;
			case SharedMove::Grab::Event::kLetGo:
				GrabLetGo(result, placed);
				break;
			}
		}

		bool HoldBack(const Key& a_key, const Protocol::WorkshopItem& a_item)
		{
			const auto grabbed = GrabbedCopy();
			if (grabbed == 0) {
				return false;
			}
			const auto it = copies.find(a_key);
			if (it == copies.end() || it->second.id != grabbed) {
				return false;
			}
			if (heldBack.size() >= MAX_HELD_BACK) {
				// The oldest goes. Every report held is of the one copy our player holds, and a piece's reports replace one
				// another: the newest say where it is. A held kScrapped is the last the host says of its piece, so it is
				// always the newest held and never the one dropped here: the copy still goes when it is let go.
				heldBack.erase(heldBack.begin());
			}
			heldBack.emplace_back(a_key, a_item);
			return true;
		}

		void NoteGrabPlaced(const RE::TESObjectREFR* a_item)
		{
			if (a_item && GrabHolds(a_item->GetFormID())) {
				grabPlaced = true;
			}
		}

		// A wrecked copy of the host's piece the player pressed Repair on (workshop mode's Accept: SelectKeyHook): asked of the
		// host as a numbered request, never repaired here (nothing leaves this player's workbench or pockets, and the copy
		// stays wrecked until the host's game says its piece is whole). One press, as vanilla's repair is. On the main thread (the
		// Accept's hook, on the UI's thread, hands the press over: PostRepair).
		void AskRepair(RE::TESObjectREFR& a_copy)
		{
			MainThread::Assert("WorkshopSync::AskRepair");
			const auto id = a_copy.GetFormID();
			const auto key = KeyOfCopy(id);
			const auto benchId = BenchOfCopy(a_copy);
			if (!HandsOver() || !EditAllowed() || !key || benchId == 0 || taught.IsNotOwned(benchId)) {
				++repairsNotAsked;
				Hud::Notify(Text::Get(WorkshopDamage::REFUSED_NOTICE));
				REX::INFO("WorkshopSync: the repair of our copy {:08X} not asked ({})", id, WhyNotAdmitted(a_copy));
				return;
			}
			const auto seq = requests.Open(Protocol::WorkshopRequestOp::kRepair, id, benchId, Clock::now(), HandleOf(id));
			if (!seq) {
				++repairsNotAsked;
				Hud::Notify(Text::Get(WorkshopDamage::REFUSED_NOTICE));
				return;
			}
			MarkAsked(id, Protocol::WorkshopRequestOp::kRepair);
			Protocol::WorkshopRequest request;
			request.seq = *seq;
			request.op = Protocol::WorkshopRequestOp::kRepair;
			request.workshop = benchId;
			request.target = key->second;
			PushShared(request);
			requests.Asked(*seq, request, sessionWords.Of(key->first, key->second));  // asked again if the link fails before its answer
			++repairsAsked;
			REX::INFO("WorkshopSync: the repair of our copy {:08X} of player {}'s {:08X} at workbench {:08X} asked of the host as request {} (nothing repaired here)", id, key->first,
				key->second, benchId, *seq);
		}

		// Workshop::RequestStoreCallback's Run's call of Workshop::DestroyItem (STORE_ACCEPT_CALL), in both games, judged as the
		// scrap confirmation's Yes is (SharedWorkshop::OnScrapAccept): the box is modal and may have stood open a while, so a
		// reference gone meanwhile (the host's report took the copy: disabled, its handle still resolving; the host's own piece a
		// friend's request took first) is never given to the engine (it would store a piece from nothing into our own list,
		// delete it outside WorkshopPower::Remove and tell Papyrus of a reference it never registered); a copy, or a reference
		// that was one, is asked of the host while admitted, else refused with a notice; anything else is the player's own
		// piece, stored as ever. The main thread (the box's callback).
		void StoreAcceptHook(RE::Workshop::ContextData& a_context, RE::NiPointer<RE::TESObjectREFR>& a_ref, bool a_store, bool a_onlyDisconnect, bool a_quiet)
		{
			if (a_ref) {
				MainThread::Assert("WorkshopSync::StoreAcceptHook");
				const auto id = a_ref->GetFormID();
				const bool gone = a_ref->IsDisabled() || a_ref->IsDeleted();
				const bool copy = Blocked(*a_ref) || IsCopy(a_ref.get()) || InGraveyard(a_ref.get());
				switch (SharedWorkshop::OnScrapAccept(gone, copy, AdmitsCopy(*a_ref))) {
				case SharedWorkshop::ScrapAccept::kRefuseGone:
					storesRefused.fetch_add(1);
					REX::INFO("WorkshopSync: the store box's Yes on {:08X} refused: {} already (copy={}); nothing stored", id, a_ref->IsDeleted() ? "deleted" : "disabled", copy);
					Hud::Notify(Text::Get("workshop.shared.store_gone"));
					return;
				case SharedWorkshop::ScrapAccept::kRefuseCopy:
					storesRefused.fetch_add(1);
					REX::INFO("WorkshopSync: the store box's Yes on copy {:08X} refused: no longer admitted ({}, hostGone={}); nothing stored", id, WhyNotAdmitted(*a_ref), hostGone);
					Hud::Notify(Text::Get("workshop.shared.store_refused"));
					return;
				case SharedWorkshop::ScrapAccept::kAsk:
					AskStore(*a_ref);
					return;
				case SharedWorkshop::ScrapAccept::kEngine:
					if (WorldAccept(*a_ref, true)) {
						return;  // the settlement's own piece at a settlement the host's game runs: asked of the host, or refused
					}
					break;
				}
			}
			if (a_ref) {
				Storage::OwnScrap();  // the piece goes into the workbench: a piece placed in the same moment is not judged
			}
			originalDestroyItem(a_context, a_ref, a_store, a_onlyDisconnect, a_quiet);
		}

		// The main thread (the requests and adoptLater are its own; the keys' hooks read askedView instead).
		bool IsPendingPiece(std::uint32_t a_id)
		{
			if (requests.IsPending(a_id)) {
				return true;
			}
			return std::ranges::any_of(adoptLater, [&](const auto& a_later) { return a_later.first.piece == a_id && !a_later.first.dropped; });  // answered, not yet ours to adopt: still not ours to report
		}

		bool IsReportedPiece(std::uint32_t a_id) { return requests.IsReported(a_id); }

		const char* PendingNoticeOf(std::uint32_t a_id)
		{
			return NoticeOfOp(requests.PendingOp(a_id).value_or(Protocol::WorkshopRequestOp::kScrap));
		}

		// ---- The host's side ------------------------------------------------------------------------------

		void SendAnswer(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why, std::uint32_t a_made)
		{
			PushShared(Protocol::Encode(Protocol::WorkshopAnswer{ a_request.seq, a_request.playerId, a_request.op, a_why, a_request.workshop, a_made }, Protocol::MessageType::kReportWorkshopAnswer));
		}

		void Answer(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why, std::uint32_t a_made)
		{
			if (waitedRefusals.Said(a_request, a_why)) {  // still away: answered as before, and not said again
				SendAnswer(a_request, a_why, a_made);
				return;
			}
			waitedRefusals.Note(a_request, a_why);
			if (a_why == Protocol::WorkshopAnswer::Why::kApplied) {
				waitedBuilt.Done(a_request, a_made, Clock::now());
			}
			++(a_why == Protocol::WorkshopAnswer::Why::kApplied ? requestsServed : requestsRefused);
			if (a_why == Protocol::WorkshopAnswer::Why::kApplied && (a_request.op == Protocol::WorkshopRequestOp::kBuild || a_request.op == Protocol::WorkshopRequestOp::kWire)) {
				served.Made(a_request, a_made);  // asked again (the friend's link failed), answered again with this piece
			}
			if (Protocol::WorkshopRequestOp::IsEdit(a_request.op) && (a_why == Protocol::WorkshopAnswer::Why::kApplied || a_why == Protocol::WorkshopAnswer::Why::kFailed)) {
				served.Ran(a_request, a_why, a_made);  // ...and a scrap, a store or a move that ran never runs again
			}
			REX::INFO("WorkshopSync: player {}'s request {} ({}) at workbench {:08X}: {}{}", a_request.playerId, a_request.seq,
				Protocol::OpName(a_request.op), a_request.workshop, Protocol::Name(a_why),
				a_made != 0 ? std::format(", {} {:08X}", a_request.op == Protocol::WorkshopRequestOp::kScrap ? "scrapped" : a_request.op == Protocol::WorkshopRequestOp::kStore ? "stored" : a_request.op == Protocol::WorkshopRequestOp::kMove ? "moved" : "made", a_made) : std::string{});
			if (answersLost && (a_request.op == Protocol::WorkshopRequestOp::kBuild || a_request.op == Protocol::WorkshopRequestOp::kWire || Protocol::WorkshopRequestOp::IsEdit(a_request.op))) {
				REX::INFO("WorkshopSync: player {}'s request {} answered, the answer not sent (wsmode lose: a lost answer)", a_request.playerId, a_request.seq);
				return;
			}
			SendAnswer(a_request, a_why, a_made);
		}

		// A piece of ours (not a copy, not one being made) of a build request's base at its workbench, standing at its spot with
		// its angles: made for it before our game reloaded or started again (Served is empty then), its answer lost. 0: none.
		std::uint32_t OurPieceAtSpot(const Protocol::WorkshopRequest& a_request)
		{
			Protocol::WorkshopItem item;
			item.workshop = a_request.workshop;
			item.base = a_request.base;
			std::copy(a_request.position.begin(), a_request.position.end(), item.position);
			const auto found = AtSpot(item, [&](RE::TESObjectREFR* a_ref) {
				const auto bench = BenchOf(*a_ref);
				if (!bench || bench->GetFormID() != a_request.workshop ||
					std::ranges::any_of(making, [&](const Making& a_making) { return a_making.ref.get().get() == a_ref; }) ||
					served.GaveToAnother(a_ref->GetFormID(), a_request)) {
					return false;
				}
				const auto now = TransformOf(*a_ref);
				auto       asked = now;  // (the place is AtSpot's: within ADOPT_RADIUS)
				std::copy(a_request.rotation.begin(), a_request.rotation.end(), asked.rotation);
				asked.scale = a_request.scale;
				return WorkshopMove::Same(now, asked);
			});
			return found ? found->GetFormID() : 0;
		}

		// Friends' pieces whose scripts weren't bound when they were placed (PlacedByPlayer): looked at again each frame.
		struct Unbound
		{
			RE::ObjectRefHandle ref;
			Clock::time_point   since;
		};
		std::vector<Unbound> placedUnbound;

		// Tells a friend's piece that a player placed it, when a script of it has a property for that; what was done.
		PlacedByPlayer::Do TellPlacedByPlayer(RE::TESObjectREFR& a_ref, Clock::duration a_since)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm) {
				return PlacedByPlayer::Do::kNothing;
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), &a_ref);
			std::vector<RE::BSTSmartPointer<RE::BSScript::Object>> scripts;  // read once the VM's lock of the bound ones is let go
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				const auto type = a_object ? a_object->type.get() : nullptr;
				if (type && _stricmp(type->GetName(), "ObjectReference") != 0) {
					scripts.emplace_back(a_object);
				}
				return Papyrus::BOUND_NEXT;
			} };
			if (handle != handles.EmptyHandle()) {
				vm->ForEachBoundObject(handle, visit);
			}
			PlacedByPlayer::Look    look{ .bound = !scripts.empty() };
			RE::BSScript::Variable* flag = nullptr;
			std::string             script;
			for (const auto& object : scripts) {
				const auto value = object->GetProperty(RE::BSFixedString{ PlacedByPlayer::PROPERTY });
				if (value && value->is<bool>()) {
					flag = value;
					script = object->type->GetName();
					look.value = RE::BSScript::get<bool>(*value);
					break;
				}
			}
			if (!look.bound) {
				const auto names = BaseScripts::Of(a_ref.GetObjectReference());
				look.carries = names && !names->empty();
			}
			const auto next = PlacedByPlayer::Next(look, a_since);
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(a_since).count();
			if (flag && (next == PlacedByPlayer::Do::kSet || next == PlacedByPlayer::Do::kSetLate)) {
				*flag = true;
				if (next == PlacedByPlayer::Do::kSet) {
					REX::INFO("WorkshopSync: {:08X}, a friend's build: its {}.{} set, as a player placed it ({} ms after)", a_ref.GetFormID(), script, PlacedByPlayer::PROPERTY, ms);
				} else {
					REX::WARN("WorkshopSync: {:08X}, a friend's build: its {}.{} set only {} ms after it was placed: its script may have read it before", a_ref.GetFormID(), script,
						PlacedByPlayer::PROPERTY, ms);
				}
			} else if (next == PlacedByPlayer::Do::kGiveUp) {
				REX::WARN("WorkshopSync: {:08X}, a friend's build: no script bound to it {} ms after it was placed; not looked at for {} again", a_ref.GetFormID(), ms, PlacedByPlayer::PROPERTY);
			}
			return next;
		}

		void PlacedByPlayerFrame(Clock::time_point a_now)
		{
			std::erase_if(placedUnbound, [&](const Unbound& a_one) {
				const auto ref = a_one.ref.get();
				return !ref || ref->IsDeleted() || TellPlacedByPlayer(*ref, a_now - a_one.since) != PlacedByPlayer::Do::kWait;
			});
		}

		// The engine's placement steps on a piece of ours, as SharedWorkshop::Finish drives them.
		struct FinishEngine
		{
			RE::TESObjectREFR& ref;
			RE::TESObjectREFR& bench;
			bool               forFriend;  // built for a friend (PlacedByPlayer), not our own
			std::string        log;

			BenchScope Bench() { return BenchScope{ bench }; }

			void Do(SharedWorkshop::Step a_step)
			{
				using ref_t = void (*)(RE::TESObjectREFR&);
				using link_t = void (*)(RE::TESObjectREFR&, bool, RE::TESObjectREFR*);
				using furniture_t = void (*)(RE::TESObjectREFR&, bool);
				using snapped_t = void (*)(RE::Workshop::ContextData&, RE::TESObjectREFR&, RE::Workshop::PlacementItemData&);
				using clear_t = void (*)(RE::Workshop::PlacementItemData*);
				using extra_t = void (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&);
				using navmesh_t = void (*)(RE::TESObjectREFR*, bool);
				using source_t = RE::BSTEventSource<RE::Workshop::ItemPlacedEvent>* (*)();
				static REL::Relocation<link_t>      link{ SET_IS_WORKSHOP_ITEM };
				static REL::Relocation<ref_t>       budget{ BUDGET_ADD_OBJECT };
				static REL::Relocation<ref_t>       makeStatic{ MAKE_REFERENCE_STATIC };
				static REL::Relocation<furniture_t> furniture{ SET_FURNITURE_USED };
				static REL::Relocation<snapped_t>   snapped{ CHECK_SNAPPED_POWER };
				static REL::Relocation<clear_t>     clear{ PLACEMENT_DATA_CLEAR };
				static REL::Relocation<extra_t>     addItem{ EXTRA_ADD_ITEM };
				static REL::Relocation<ref_t>       terminals{ ESTABLISH_TERMINAL_LINKS };
				static REL::Relocation<navmesh_t>   navmesh{ UPDATE_DYNAMIC_NAVMESH };
				static REL::Relocation<ref_t>       powerRating{ CALCULATE_POWER_RATING };
				static REL::Relocation<ref_t>       recount{ RECALCULATE_RESOURCES };
				static REL::Relocation<source_t>    source{ PLACED_EVENT_SOURCE };
				log += std::format("{}{}", log.empty() ? "" : " ", SharedWorkshop::Name(a_step));
				switch (a_step) {
				case SharedWorkshop::Step::kLink:
					link(ref, true, &bench);
					if (BenchOf(ref) != &bench) {
						log += "(not taken)";  // issue 1458: tells a link that never took from one cut later
					}
					break;
				case SharedWorkshop::Step::kBudget: {
					BudgetScope totals{ bench };  // the bench's own totals (not another settlement's, nor 0 after a load), plus this piece
					budget(ref);
					break;
				}
				case SharedWorkshop::Step::kStatic:
					makeStatic(ref);
					break;
				case SharedWorkshop::Step::kFurniture:
					furniture(ref, false);
					break;
				case SharedWorkshop::Step::kSnap: {
					// A placement data of our own for the piece's connect points (PlacementItemData::Set reads them off the 3D):
					// the engine's memory, never run through a C++ destructor, cleared by the engine's own Clear (which frees
					// what Set made).
					const auto player = RE::PlayerCharacter::GetSingleton();
					if (!player || !player->parentCell) {
						log += "(no player cell)";
						break;
					}
					const auto memory = RE::aligned_alloc(alignof(RE::Workshop::PlacementItemData), sizeof(RE::Workshop::PlacementItemData));
					if (!memory) {
						log += "(no memory)";
						break;
					}
					std::memset(memory, 0, sizeof(RE::Workshop::PlacementItemData));
					const auto data = static_cast<RE::Workshop::PlacementItemData*>(memory);
					RE::Workshop::ContextData context{ player };
					data->Set(ref);
					snapped(context, ref, *data);
					clear(data);
					RE::aligned_free(memory);
					break;
				}
				case SharedWorkshop::Step::kAddItem:
					if (const auto data = WorkshopDataOf(&bench)) {
						addItem(data, ref);
					} else {
						log += "(no workshop data)";
					}
					break;
				case SharedWorkshop::Step::kTerminals:
					terminals(ref);
					break;
				case SharedWorkshop::Step::kNavmesh:
					navmesh(&ref, true);
					break;
				case SharedWorkshop::Step::kPower:
					powerRating(bench);
					break;
				case SharedWorkshop::Step::kResources:
					recount(bench);
					break;
				case SharedWorkshop::Step::kEvent:
					if (forFriend && TellPlacedByPlayer(ref, {}) == PlacedByPlayer::Do::kWait) {
						placedUnbound.push_back({ ref.GetHandle(), Clock::now() });
					}
					if (const auto events = source()) {
						RE::Workshop::ItemPlacedEvent event{ RE::NiPointer<RE::TESObjectREFR>{ &bench }, RE::NiPointer<RE::TESObjectREFR>{ &ref } };
						events->Notify(event);
					} else {
						log += "(no event source)";
					}
					break;
				}
			}
		};

		// Finishes a piece of ours at the workbench with the engine's steps; what ran. a_forFriend: a friend built it.
		std::string FinishPiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, bool a_forFriend)
		{
			// With our own workshop mode open, what it holds before and after the finish (said once per finish): the host's ghost
			// must come out of a friend's build as it went in (the same piece, still new, still placeable where it stood).
			const bool menu = OpenMenus::Open(OpenMenus::Menu::kWorkshop);
			const auto before = PlacementNow();
			std::size_t done = 0;
			FinishEngine engine{ a_ref, a_bench, a_forFriend };
			{
				NewItemScope newItem;  // a new piece: its scripts started, its loaded event sent, its power's initial state set
				done = SharedWorkshop::Finish(engine);
			}
			finishSteps += static_cast<std::uint32_t>(done);
			++finishedHere;
			if (menu) {
				const auto after = PlacementNow();
				const bool same = after.handle == before.handle && after.newItem == before.newItem && after.editing == before.editing && after.canPlace == before.canPlace;
				REX::INFO("WorkshopSync: {:08X} finished while our workshop mode is open: its placement item {} (handle {:08X} -> {:08X}, newItem {} -> {}, editing {} -> {}, canPlace {} -> {})",
					a_ref.GetFormID(), same ? "unchanged" : "CHANGED", before.handle, after.handle, before.newItem, after.newItem, before.editing, after.editing, before.canPlace,
					after.canPlace);
			}
			return engine.log;
		}

		// The radiator half of the engine's wiring, for one end of a new wire: an end that radiates power (a pylon, a conduit) and
		// takes none itself gets PowerUtils::UpdateMovingWirelessItem, which connects the receivers in its range it doesn't reach
		// yet (a light placed under a pylon that stood on an unpowered grid isn't always connected when it is placed; the
		// engine's own wiring connects it then). A receiver end, or one that radiates nothing, is left alone (GathersReceivers).
		// What was done, for the log ("" when nothing). The caller has the bench set as workshop mode's current one.
		std::string GatherAtRadiator(RE::TESObjectREFR& a_end, RE::Workshop::ExtraData& a_data)
		{
			using update_t = void (*)(RE::TESObjectREFR&, RE::Workshop::ExtraData&);
			static REL::Relocation<update_t> update{ UPDATE_MOVING_WIRELESS };
			const auto                       values = RE::ActorValue::GetSingleton();
			const auto                       radiation = values && values->powerRadation ? a_end.GetActorValue(*values->powerRadation) : 0.0f;
			if (radiation <= 0.0f) {
				return {};
			}
			const bool receiver = RE::PowerUtils::ItemIsPowerReceiver(&a_end);
			if (!SharedWorkshop::GathersReceivers(radiation > 0.0f, receiver)) {
				return std::format("{:08X}(radiates {:.0f}, a receiver: left)", a_end.GetFormID(), radiation);
			}
			update(a_end, a_data);
			return std::format("{:08X}(radiates {:.0f}: its receivers gathered)", a_end.GetFormID(), radiation);
		}

		// The wire given its shape between its two ends by the workshop's own shaping (SHAPE_WIRE, +38DB50), with no context
		// (the path the engine's code allows: its placement check skipped) and node 0 at both ends, as ConnectSpline is given.
		// The argument order is PlaceCurrentReference's (+399465): the wire, then the end it was strung to, then the first.
		// Whether the workshop's own check (+38CED0) passed it; it is shaped either way.
		bool ShapeBetweenEnds(RE::TESObjectREFR& a_wire, RE::TESObjectREFR& a_from, RE::TESObjectREFR& a_to)
		{
			using shape_t = bool (*)(void*, RE::TESObjectREFR*, RE::TESObjectREFR*, std::uint32_t, RE::TESObjectREFR*, std::uint32_t);
			static REL::Relocation<shape_t> shape{ SHAPE_WIRE };
			// The check leaves its verdict in the byte that says whether what our player holds may be put down (+38CED0, 2195059,
			// writes +30F6EE6): theirs is put back, or a piece in a bad place could be put down on this wire's word.
			static REL::Relocation<std::uint8_t*> canPlace{ CAN_PLACE };
			const auto                            theirs = *canPlace;
			const bool                            passed = shape(nullptr, &a_wire, &a_to, 0, &a_from, 0);
			*canPlace = theirs;
			return passed;
		}

		// A wire between two of our pieces, strung with SharedWorkshop::StringWire's steps: as wswire strings one (SplineUtils::
		// ConnectSpline, the workshop's shaping, Workshop::ExtraData::AddConnection, the bench link, the spline rebuilt), plus the radiator ends'
		// receivers gathered, the wire static, the bench's totals and the placed event. Nothing after the connection decides an
		// end's power again (SharedWorkshop.h, WireStep). The engine's own wiring (Workshop::PlaceCurrentReference) runs
		// PowerUtils::UpdateMovingWirelessItem on both ends after AddConnection, but inside workshop mode; this path runs outside
		// it, where on a receiver end the call unpowers the light (the first version made it on both ends, and on the rig the
		// light the friend wired went dark: out of the grid's powered set, PowerOff fired, the wired edge kept). So it runs on
		// radiator ends only (kRadiatorWireless, GatherAtRadiator), never on a receiver. Its shape is reported once drawn (the
		// moved-wire check), as a moved piece's wires are.
		struct WireEngine
		{
			RE::TESObjectREFR&       from;
			RE::TESObjectREFR&       to;
			RE::TESObjectREFR&       bench;
			RE::TESObjectREFR&       wire;
			RE::Workshop::ExtraData& data;
			std::string              log;

			BenchScope Bench() { return BenchScope{ bench }; }

			void Do(SharedWorkshop::WireStep a_step)
			{
				using add_t = void (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&, RE::TESObjectREFR&, RE::TESObjectREFR*);
				using ref_t = void (*)(RE::TESObjectREFR&);
				using link_t = void (*)(RE::TESObjectREFR&, bool, RE::TESObjectREFR*);
				using source_t = RE::BSTEventSource<RE::Workshop::ItemPlacedEvent>* (*)();
				static REL::Relocation<add_t>    addConnection{ ADD_CONNECTION };
				static REL::Relocation<ref_t>    makeStatic{ MAKE_REFERENCE_STATIC };
				static REL::Relocation<link_t>   link{ SET_IS_WORKSHOP_ITEM };
				static REL::Relocation<source_t> source{ PLACED_EVENT_SOURCE };
				log += std::format("{}{}", log.empty() ? "" : " ", SharedWorkshop::Name(a_step));
				switch (a_step) {
				case SharedWorkshop::WireStep::kLink:
					link(wire, true, &bench);  // as the engine's wiring links a wire: the bench link and the location's special ref
					break;
				case SharedWorkshop::WireStep::kSpline:
					RE::SplineUtils::ConnectSpline(&from, 0, &to, 0, &wire);
					break;
				case SharedWorkshop::WireStep::kShape:
					if (!ShapeBetweenEnds(wire, from, to)) {
						log += "(shaped; the workshop's wire check says no)";
					}
					break;
				case SharedWorkshop::WireStep::kConnect:
					addConnection(&data, from, to, &wire);  // the grids merged and evaluated: the ends' power decided here
					break;
				case SharedWorkshop::WireStep::kRadiatorWireless:
					for (const auto end : { &from, &to }) {
						if (const auto done = GatherAtRadiator(*end, data); !done.empty()) {
							log += std::format("({})", done);
						}
					}
					break;
				case SharedWorkshop::WireStep::kCount:
					// Counted in the budget once its spline is drawn (CountWiresLater): the engine counts a placed wire's drawn 3D, and
					// ours has none yet (a count of 0 now, the real count off at a later scrap, would drift the budget down).
					wiresToCount.push_back({ wire.GetHandle(), bench.GetFormID(), Clock::now() });
					break;
				case SharedWorkshop::WireStep::kRebuild:
					if (const auto tasks = RE::TaskQueueInterface::GetSingleton()) {
						tasks->QueueRebuildBendableSpline(wire, false, nullptr);
					}
					break;
				case SharedWorkshop::WireStep::kStatic:
					makeStatic(wire);
					break;
				case SharedWorkshop::WireStep::kResources:
					RecountBench(bench);
					break;
				case SharedWorkshop::WireStep::kEvent:
					if (const auto events = source()) {
						RE::Workshop::ItemPlacedEvent event{ RE::NiPointer<RE::TESObjectREFR>{ &bench }, RE::NiPointer<RE::TESObjectREFR>{ &wire } };
						events->Notify(event);
					} else {
						log += "(no event source)";
					}
					break;
				case SharedWorkshop::WireStep::kEndWireless:
					break;  // never in WIRE_STEPS: it would undo the power the connection gave the ends
				}
			}
		};

		RE::TESObjectREFR* MakeWire(RE::TESObjectREFR& a_from, RE::TESObjectREFR& a_to, RE::TESObjectREFR& a_bench)
		{
			const auto data = WorkshopDataOf(&a_bench);
			const auto spline = RE::TESForm::GetFormByID<RE::TESBoundObject>(WIRE_BASE);
			const auto cell = a_from.GetParentCell();
			if (!data || !spline || !cell) {
				return nullptr;
			}
			RE::NEW_REFR_DATA place;
			place.location = a_from.data.location;
			place.direction = a_from.data.angle;
			place.object = spline;
			place.interior = cell->IsInterior() ? cell : nullptr;
			place.world = cell->IsInterior() ? nullptr : cell->worldSpace;
			place.clearStillLoadingFlag = true;
			const auto handle = EngineRefs::CreateReferenceAtLocation(place);
			const auto wire = handle.get();
			if (!wire) {
				return nullptr;
			}
			{
				NewItemScope newItem;  // a new piece for MakeReferenceStatic
				WireEngine   engine{ a_from, a_to, a_bench, *wire, *data, {} };
				SharedWorkshop::StringWire(engine);  // the bench set as workshop mode's current one for every step
				REX::INFO("WorkshopSync: wire {:08X} strung from {:08X} to {:08X} at workbench {:08X}: {}", wire->GetFormID(), a_from.GetFormID(), a_to.GetFormID(),
					a_bench.GetFormID(), engine.log);
			}
			CheckWiresLater(&a_from, &a_bench);  // reported again with its shape once drawn
			++wiresMadeHere;
			return wire.get();
		}

		// Whether a wire can end on this piece, read as the engine's wire filter reads it (SharedWorkshop::TakesWire).
		bool TakesWire(const RE::TESObjectREFR& a_ref)
		{
			static REL::Relocation<RE::BGSKeyword**> keyword{ POWER_KEYWORD };
			const auto                               values = RE::ActorValue::GetSingleton();
			const auto                               info = values ? values->workshopPowerConnection : nullptr;
			const float                              connection = info ? a_ref.GetActorValue(*info) : 0.0f;
			return SharedWorkshop::TakesWire(connection, *keyword && static_cast<const RE::IKeywordFormBase&>(a_ref).HasKeyword(*keyword));
		}

		// A friend's wire the host's game refused or failed to string, said with what the host's game found (#590: a guest's
		// generator-to-beacon wire, strung once, then asked seven times more and refused as wired already; what the guest's
		// game showed of the first wire is what the next log has to tell). Each end as it stands here; for one wired already,
		// what joins the two on our grids (SharedWorkshop::Joining, WhatJoins). A standing, drawn wire of ours between them is
		// reported again (ReportsAgain): a friend's game that strings a second wire shows none, and a copy it lost or never
		// drew comes back so (an ordinary placed report: one it holds already stays as it is). The first few are said.
		constexpr std::uint32_t MAX_WIRE_REFUSALS_SAID = 32;
		std::uint32_t           wireRefusalsSaid = 0;
		std::uint32_t           wiresReportedAgain = 0;  // our wires reported again for a friend's second wire

		std::string WireEndText(std::uint32_t a_id, const RE::TESObjectREFR* a_bench)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			if (!ref) {
				return std::format("{:08X}(no reference here)", a_id);
			}
			const auto base = ref->GetObjectReference();
			const auto bench = BenchOf(*ref);
			return std::format("{:08X}(base {:08X}{}{}{}, workbench {:08X}{}, takes a wire {}, 3D {})", a_id, base ? base->GetFormID() : 0, ref->IsDeleted() ? ", deleted" : "",
				ref->IsDisabled() ? ", switched off" : "", IsCopy(ref) ? ", a copy" : "", bench ? bench->GetFormID() : 0, bench && bench != a_bench ? " (not the request's)" : "",
				TakesWire(*ref) ? "yes" : "no", ref->Get3D() ? "yes" : "no");
		}

		void SayWireRefused(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why)
		{
			if (a_request.op != Protocol::WorkshopRequestOp::kWire) {
				return;
			}
			const auto  bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			std::string joins;
			std::size_t again = 0;
			if (a_why == Protocol::WorkshopAnswer::Why::kAlreadyWired && bench) {
				for (const auto connector : SharedWorkshop::Joining(GridsOf(bench), a_request.wireFrom, a_request.wireTo)) {
					const auto ref = connector != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(connector) : nullptr;
					const bool wire = ref && IsWire(ref->GetObjectReference());
					const auto what = SharedWorkshop::WhatJoins(connector, ref != nullptr, ref && (ref->IsDeleted() || ref->IsDisabled()), wire, ref && IsCopy(ref),
						wire && WireShapeOf(*ref).has_value());
					const bool sentAgain = SharedWorkshop::ReportsAgain(what) && ReportRef(ref, bench, Protocol::WorkshopOp::kPlaced);
					again += sentAgain ? 1 : 0;
					joins += std::format("{}{:08X} ({}{})", joins.empty() ? "" : ", ", connector, SharedWorkshop::Name(what), sentAgain ? ", reported again" : "");
				}
				wiresReportedAgain += static_cast<std::uint32_t>(again);
			}
			if (wireRefusalsSaid >= MAX_WIRE_REFUSALS_SAID) {
				return;
			}
			++wireRefusalsSaid;
			REX::INFO("WorkshopSync: player {}'s wire (request {}) at workbench {:08X} not strung ({}): from {} to {}{}{}", a_request.playerId, a_request.seq, a_request.workshop,
				Protocol::Name(a_why), WireEndText(a_request.wireFrom, bench), WireEndText(a_request.wireTo, bench),
				a_why == Protocol::WorkshopAnswer::Why::kAlreadyWired ? "; our grids join them by: " : "",
				a_why == Protocol::WorkshopAnswer::Why::kAlreadyWired ? (joins.empty() ? std::string{ "nothing (read again: joined no more)" } : joins) : std::string{});
		}

		// What the host's game finds of a request (SharedWorkshop::Refusal looks in this order).
		// Whether the friend who asks isn't at the workbench's settlement (SharedWorkshop::AskerNear): where their game last said
		// they are, in the workbench's own cell (an interior) or worldspace. A bench we can't place isn't judged here (the other
		// refusals have it: unknown, not loaded). Said once per player.
		bool AskerAway(const Protocol::WorkshopRequest& a_request, const RE::TESObjectREFR* a_bench)
		{
			if (a_request.playerId == 0 || !a_bench || !a_bench->parentCell) {  // (0: our own console's, a dev path: our player asks)
				return false;
			}
			std::string why;
			auto        at = std::optional<RE::NiPoint3>{};
			if (WaitingServed::Waited(a_request)) {
				// Asked while we were away: where they stood then (they may be anywhere by now, or have left).
				const auto cell = a_bench->parentCell;
				const auto then = WaitingServed::AskedFrom(a_request, cell->IsInterior() ? cell->GetFormID() : 0, cell->worldSpace ? cell->worldSpace->GetFormID() : 0);
				if (then) {
					at = RE::NiPoint3{ (*then)[0], (*then)[1], (*then)[2] };
				} else {
					why = "somewhere else as they asked";
				}
			} else {
				at = RemotePlayers::PositionIn(a_request.playerId, a_bench->parentCell, &why);
			}
			const auto& bench = a_bench->data.location;
			const auto  asker = at ? std::optional{ std::array{ at->x, at->y, at->z } } : std::nullopt;
			if (SharedWorkshop::AskerNear(asker, { bench.x, bench.y, bench.z })) {
				return false;
			}
			if (awayTold.size() < 64 && awayTold.insert(a_request.playerId).second) {
				REX::WARN("WorkshopSync: player {}'s {} at workbench {:08X} refused: they are not at that settlement ({}); their requests from away are refused (said once per player)",
					a_request.playerId, Protocol::OpName(a_request.op), a_request.workshop,
					at ? std::format("{:.0f} units from it", std::sqrt((at->x - bench.x) * (at->x - bench.x) + (at->y - bench.y) * (at->y - bench.y) + (at->z - bench.z) * (at->z - bench.z))) : why);
			}
			return true;
		}

		// Whether the workbench's settlement has spent its build budget (SharedWorkshop::BudgetFull), by its own totals: loaded
		// from the bench for the look, and put back after (BudgetScope).
		bool BudgetSpent(RE::TESObjectREFR& a_bench)
		{
			static REL::Relocation<std::uint32_t*> triangles{ BUDGET_TRIANGLES };
			static REL::Relocation<std::uint32_t*> draws{ BUDGET_DRAWS };
			static REL::Relocation<std::uint32_t*> maxTriangles{ BUDGET_MAX_TRIANGLES };
			static REL::Relocation<std::uint32_t*> maxDraws{ BUDGET_MAX_DRAWS };
			static REL::Relocation<float (*)()>    spent{ BUDGET_SPENT };
			BudgetScope scope{ a_bench };
			if (!SharedWorkshop::BudgetFull(*triangles, *draws, *maxTriangles, *maxDraws)) {
				return false;
			}
			// Full by the numbers: the game's own answer decides, so a host whose mod lifts the limit there lifts it for friends too.
			const auto share = spent();
			REX::INFO("WorkshopSync: the build budget at workbench {:08X} is full: triangles {} of {}, draws {} of {}; the game's own bar reads {:.2f}{}", a_bench.GetFormID(), *triangles,
				*maxTriangles, *draws, *maxDraws, share, share < 1.0f ? ", so more may be built" : "");
			return share >= 1.0f;
		}

		// A friend's scrap or store of a piece the settlement came with that is loose here: linked in the friend's game when they
		// moved it, and here not (the move was refused by an older version, or came before this game's world).
		UnlinkedPiece::Take LooseTarget(RE::TESObjectREFR& a_target, RE::TESObjectREFR* a_bench)
		{
			if (!a_bench || &a_target == a_bench || !IsWorkbenchAnchor(a_bench) || !Protocol::IsShareableRef(a_target.GetFormID()) || IsCopy(&a_target) || Blocked(a_target) ||
				IsWorkbenchAnchor(&a_target)) {
				return UnlinkedPiece::Take::kRefuse;
			}
			return JudgePiece(a_target, *a_bench, 0).take;
		}

		// Whether the piece is that workbench's: linked to it, or linked to none and one we reported built there that still stands.
		// Pieces built at The Castle stood with no link within seconds (issue 1458), and a friend's every edit of them was
		// refused as no piece of ours. Tied back as the edit is served (LinkLoose).
		bool AtBench(const RE::TESObjectREFR& a_ref, const RE::TESObjectREFR& a_bench)
		{
			if (const auto linked = BenchOf(a_ref)) {
				return linked == &a_bench;
			}
			return Protocol::IsRuntimeRef(a_ref.GetFormID()) &&
			       compare.BenchTold(a_ref.GetFormID(), const_cast<RE::TESObjectREFR&>(a_ref).GetHandle().get_handle(), BaseIdOf(a_ref)) == a_bench.GetFormID();
		}

		SharedWorkshop::Facts FactsOf(const Protocol::WorkshopRequest& a_request)
		{
			SharedWorkshop::Facts facts;
			const auto            bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			facts.benchKnown = IsWorkbenchAnchor(bench);
			facts.hostOwned = facts.benchKnown && HostsBench(bench);
			facts.benchOpened = facts.benchKnown && WorkshopDataOf(bench) != nullptr;  // made by the engine when the workshop is first opened; saved with the bench
			facts.inWorkshopMode = OpenMenus::Open(OpenMenus::Menu::kWorkshop);
			Protocol::WorkshopItem spot;
			spot.workshop = a_request.workshop;
			if (a_request.op == Protocol::WorkshopRequestOp::kWire) {
				const auto from = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.wireFrom);
				const auto to = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.wireTo);
				facts.endsKnown = from && to && !from->IsDeleted() && !to->IsDeleted() && !from->IsDisabled() && !to->IsDisabled();
				facts.endsAtBench = facts.endsKnown && bench && AtBench(*from, *bench) && AtBench(*to, *bench) && !IsWire(from->GetObjectReference()) &&
				                    !IsWire(to->GetObjectReference()) && !IsCopy(from) && !IsCopy(to) && from != to;
				// The vanilla rules workshop mode's own wiring keeps (its wire filter): both ends take a wire, and no wire joins them
				// yet. Read again when the wire is made: two requests for one wire both pass here before either is strung.
				facts.endsTakeWire = facts.endsAtBench && TakesWire(*from) && TakesWire(*to);
				facts.alreadyWired = facts.endsAtBench && SharedWorkshop::Joined(GridsOf(bench), from->GetFormID(), to->GetFormID());
				facts.targetHeld = facts.endsKnown && (InHostsHands(*from) || InHostsHands(*to));
				if (facts.endsKnown) {
					spot.position[0] = from->data.location.x;
					spot.position[1] = from->data.location.y;
					spot.position[2] = from->data.location.z;
				}
			} else if (a_request.op == Protocol::WorkshopRequestOp::kScrap) {
				const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
				facts.editAllowed = WaitingServed::MayEdit(a_request, EditAllowed());
				// Workshop mode open here at another workbench: the engine's scrap would fill its build list from this one (Refusal).
				facts.otherBenchOpen = facts.inWorkshopMode && OpenBench() != 0 && OpenBench() != a_request.workshop;
				facts.targetKnown = target && !target->IsDeleted() && !target->IsDisabled();
				// One of this workbench's own pieces: linked to it, not a copy of a friend's (the friend's game scraps those), not the
				// workbench itself (never a piece: ReportRef), a wire is one (the engine's scrap has branches for it; the friend's key asks at once,
				// it has no recipe for the engine's test or confirmation).
				facts.targetAtBench = facts.targetKnown && bench && target != bench && AtBench(*target, *bench) && !IsCopy(target) && !IsWorkbenchAnchor(target);  // a wire too: linked to the bench as a piece is
				// ...or loose here and one the rule lets in: linked as it is served (LinkLoose).
				const auto loose = facts.targetKnown && !facts.targetAtBench ? LooseTarget(*target, bench) : UnlinkedPiece::Take::kRefuse;
				facts.targetAtBench = facts.targetAtBench || loose == UnlinkedPiece::Take::kTakeIn || loose == UnlinkedPiece::Take::kWait;
				// The engine's own scrap test, as the friend's key ran it on the copy (WorkshopCanScrapRef with false, the Scrap key's
				// flag): a settler or a companion assigned here is linked to the bench like a piece, and only a crafted or mistranslated
				// request names one, so no actor passes but a turret, whatever the test says.
				facts.targetScrappable = facts.targetAtBench && !NoTurretActor(*target) && (IsWire(target->GetObjectReference()) || CanScrap(*target));
				facts.targetLoaded = facts.targetKnown && target->Get3D() != nullptr && loose != UnlinkedPiece::Take::kWait;
				facts.targetHeld = facts.targetKnown && InHostsHands(*target);
				if (facts.targetKnown) {
					spot.position[0] = target->data.location.x;
					spot.position[1] = target->data.location.y;
					spot.position[2] = target->data.location.z;
				}
			} else if (a_request.op == Protocol::WorkshopRequestOp::kStore) {
				const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
				facts.editAllowed = WaitingServed::MayEdit(a_request, EditAllowed());
				// As for a scrap: workshop mode open here at another workbench, the engine's store would fill its build list from this one.
				facts.otherBenchOpen = facts.inWorkshopMode && OpenBench() != 0 && OpenBench() != a_request.workshop;
				facts.targetKnown = target && !target->IsDeleted() && !target->IsDisabled();
				facts.targetAtBench = facts.targetKnown && bench && target != bench && AtBench(*target, *bench) && !IsCopy(target) && !Blocked(*target) && !IsWorkbenchAnchor(target);  // a wire too
				const auto loose = facts.targetKnown && !facts.targetAtBench ? LooseTarget(*target, bench) : UnlinkedPiece::Take::kRefuse;
				facts.targetAtBench = facts.targetAtBench || loose == UnlinkedPiece::Take::kTakeIn || loose == UnlinkedPiece::Take::kWait;
				// What the engine's own Store refuses (its test on the piece, Workshop::CanStoreRef: a settler or a companion linked to the
				// bench), a request never does to it; and no actor but a turret, whatever the test says. The settlement's own pieces (the ones
				// the game's data placed, linked to this workbench: a crop, a bed, a pump) pass it as a built piece does, and a friend's
				// request names one by its form id, which is our own reference (phase 2j).
				facts.targetStorable = facts.targetAtBench && !NoTurretActor(*target) && (IsWire(target->GetObjectReference()) || EngineCanStore(*target));
				facts.targetLoaded = facts.targetKnown && target->Get3D() != nullptr && loose != UnlinkedPiece::Take::kWait;  // FinishDestroyItem takes a piece off the grids only with its 3D in
				facts.targetHeld = facts.targetKnown && InHostsHands(*target);
				if (facts.targetKnown) {
					spot.position[0] = target->data.location.x;
					spot.position[1] = target->data.location.y;
					spot.position[2] = target->data.location.z;
				}
			} else if (a_request.op == Protocol::WorkshopRequestOp::kMove) {
				// (SharedMove) The target as a store's is: one of this workbench's own pieces, no copy, no wire, not the workbench.
				// What a move asks besides is MoveFactsOf's.
				const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
				facts.editAllowed = WaitingServed::MayEdit(a_request, EditAllowed());
				facts.otherBenchOpen = facts.inWorkshopMode && OpenBench() != 0 && OpenBench() != a_request.workshop;
				facts.targetKnown = target && !target->IsDeleted() && !target->IsDisabled();
				facts.targetAtBench = facts.targetKnown && bench && target != bench && AtBench(*target, *bench) && !IsCopy(target) && !Blocked(*target) && !IsWorkbenchAnchor(target) &&
				                      !IsWire(target->GetObjectReference());
				facts.targetLoaded = facts.targetKnown && target->Get3D() != nullptr;
				facts.targetHeld = facts.targetKnown && InHostsHands(*target);
				if (facts.targetKnown) {
					spot.position[0] = target->data.location.x;
					spot.position[1] = target->data.location.y;
					spot.position[2] = target->data.location.z;
				}
			} else {
				const auto base = RE::TESForm::GetFormByID<RE::TESBoundObject>(a_request.base);
				facts.objectKnown = base != nullptr;
				facts.buildable = base && Buildable(base) && WorkshopApply::Shared(true, Equipment::IsPowerArmorFrame(base)) && (!base->As<RE::TESNPC>() || IsTurretBase(a_request.base));
				std::copy(a_request.position.begin(), a_request.position.end(), spot.position);
				facts.inReach = InReach(spot);
			}
			EngineWorld world;
			facts.benchLoaded = facts.benchKnown && world.Loaded(spot);
			facts.askerAway = facts.hostOwned && facts.benchLoaded && AskerAway(a_request, bench);
			// A build past the settlement's budget: workshop mode builds nothing more there (the friend's own budget counts no copy of ours).
			facts.budgetFull = a_request.op == Protocol::WorkshopRequestOp::kBuild && facts.hostOwned && facts.benchLoaded && facts.benchOpened && !facts.askerAway &&
			                   facts.buildable && facts.inReach && BudgetSpent(*bench);
			return facts;
		}

		// The engine's own scrap of our piece (Workshop::ScrapReference, 1.11.240: it disables the piece, takes it off the
		// workbench's grids and destroys the wires strung to it, clears its snaps and stacked children, puts the yield in the
		// workbench, unlinks it, recounts the bench, takes it out of the budget, notifies ItemDestroyedEvent and deletes it), as
		// SharedWorkshop::SCRAP_STEPS has it: inside the bench scope (the yield's container, the grids and the recount are
		// workshop mode's current workbench's) and the budget scope (Budget::RemoveObject writes the running totals to the
		// bench), with a null rewards pointer (the engine works the yield out from the piece's recipe, as workshop mode's own
		// scrap does: half its components, floored, more with Scrapper, from this game's perks). Its destroyed events run our
		// DestroyedSink inside the call: the piece and its wires are reported scrapped, so the friends' copies go. What ran.
		std::string ScrapPiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench)
		{
			static REL::Relocation<ScrapFn> scrap{ SCRAP_REFERENCE };
			const auto                      player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->parentCell) {
				return "(no player cell)";
			}
			Gifts::ContainerGoing(a_ref.GetFormID());  // our copies of the gifts in it leave it first: none goes into the yield
			const HighlightOff highlightOff{ a_ref };
			std::string log;
			{
				BenchScope bench{ a_bench };
				log += SharedWorkshop::Name(SharedWorkshop::ScrapStep::kBench);
				BudgetScope totals{ a_bench };
				log += std::format(" {}", SharedWorkshop::Name(SharedWorkshop::ScrapStep::kBudget));
				RE::Workshop::ContextData        context{ player };
				RE::NiPointer<RE::TESObjectREFR> target{ &a_ref };
				scrap(context, target, nullptr);
				log += std::format(" {}", SharedWorkshop::Name(SharedWorkshop::ScrapStep::kScrap));
			}
			gridNamedFrame = ~0ull;  // the grids changed
			++scrapsServed;
			return log;
		}

		// A wire strung between two of our pieces, as the grid work of a move remembers it.
		struct StrungWire
		{
			RE::NiPointer<RE::TESObjectREFR> wire;
			RE::NiPointer<RE::TESObjectREFR> from;
			RE::NiPointer<RE::TESObjectREFR> to;
		};

		// The engine's grab, for a piece on a grid or with wires: each wire strung to it taken off its ends, the grids and the budget
		// (its ends remembered, the wire kept, still a reference), then the piece itself off the grids, which takes every edge of it
		// with it. Not Unbuild on the piece: that unlinks it from its workbench. The wires, for PowerOn.
		std::vector<StrungWire> PowerOff(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench)
		{
			using remove_t = void (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&);
			static REL::Relocation<remove_t> removeItem{ REMOVE_GRID_ITEM };
			std::vector<StrungWire>          strung;
			for (auto& wire : WiresOf(a_ref)) {
				auto ends = EndsOf(*wire);
				if (ends.size() == 2) {
					strung.push_back({ wire, ends[0], ends[1] });
				}
				RemoveWireFromGrids(*wire);
				Unbuild(*wire, &a_bench, true);
			}
			for (const auto other : PowerBenches()) {
				if (GridsName(other, a_ref.GetFormID())) {
					removeItem(WorkshopDataOf(other), a_ref);
				}
			}
			gridNamedFrame = ~0ull;
			return strung;
		}

		// The drop: the piece on the grid again (its wireless links read where it stands now), then each wire strung as the host strings
		// a friend\x27s (SharedWorkshop::StringWire), the same wire reference: its copies keep their key and are redrawn. False when the
		// workbench has no workshop data (nothing is put back).
		bool PowerOn(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, const std::vector<StrungWire>& a_strung)
		{
			using add_t = void (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&);
			static REL::Relocation<add_t> addItem{ EXTRA_ADD_ITEM };
			const auto                    data = WorkshopDataOf(&a_bench);
			if (!data) {
				return false;
			}
			addItem(data, a_ref);
			for (const auto& wire : a_strung) {
				WireEngine engine{ *wire.from, *wire.to, a_bench, *wire.wire, *data, {} };
				SharedWorkshop::StringWire(engine);
			}
			if (!a_strung.empty()) {
				CheckWiresLater(&a_ref, &a_bench);
			}
			gridNamedFrame = ~0ull;
			return true;
		}

		// A wire of ours removed for a friend (a scrap or a store of it): what the engine's scrap does to a wire that goes with a
		// piece, one call per step as the dev scrap does it, with the bench and budget scopes set: told to the workbench's scripts
		// and reported scrapped (our DestroyedSink: the friends' copies go), taken off its ends' power links and the grids, out of
		// the budget, unlinked, switched off and deleted, the bench counted again. The engine's own scrap test refuses every wire
		// (no recipe makes one), and its yield reads a recipe, so ScrapReference is not asked to do it. What ran.
		std::string RemoveWire(RE::TESObjectREFR& a_wire, RE::TESObjectREFR& a_bench)
		{
			const RE::NiPointer<RE::TESObjectREFR> held{ &a_wire };
			const HighlightOff                     highlightOff{ a_wire };
			std::string                            log;
			{
				// Its destroyed event (below) leaves a wire not counted yet to its Unbuild (kSkip): never added, never taken out.
				struct Removing
				{
					const RE::TESObjectREFR* before;
					~Removing() { removingOurs = before; }
				} const removing{ std::exchange(removingOurs, &a_wire) };
				BenchScope bench{ a_bench };
				log += SharedWorkshop::Name(SharedWorkshop::ScrapStep::kBench);
				BudgetScope totals{ a_bench };
				log += std::format(" {}", SharedWorkshop::Name(SharedWorkshop::ScrapStep::kBudget));
				const auto ends = EndsOf(a_wire);
				NotifyDestroyed(&a_bench, a_wire);
				if (ends.size() == 2) {
					// Taking the wire off the grids by itself leaves its edge there (the rig: the grid kept naming the deleted wire as a
					// connector). Taking an end off the grids takes every edge of it: the end's other wires are strung again after, as in a move.
					auto strung = PowerOff(*ends[0], a_bench);
					std::erase_if(strung, [&](const StrungWire& a_one) { return a_one.wire.get() == &a_wire; });
					a_wire.Disable();
					a_wire.SetDelete(true);
					PowerOn(*ends[0], a_bench, strung);
					log += std::format(" wire(its end {:08X} off the grids and back with {} other wires)", ends[0]->GetFormID(), strung.size());
				} else {
					RemoveWireFromGrids(a_wire);
					Unbuild(a_wire, &a_bench, true);
					a_wire.Disable();
					a_wire.SetDelete(true);
					log += " wire(no two ends)";
				}
				RecountBench(a_bench);
			}
			gridNamedFrame = ~0ull;
			++scrapsServed;
			return log;
		}

		// The piece an edit is served on, let through though it is loose here (LooseTarget, AtBench): linked first, so the engine
		// finds it as it finds every piece of the workbench's.
		void LinkLoose(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench)
		{
			if (!BenchOf(a_ref) && !IsWire(a_ref.GetObjectReference())) {
				LinkToBench(a_ref, a_bench);
			}
		}

		// A friend's scrap of one of our pieces: checked again now (the piece may have gone, or be in the host's hands since the
		// request came), then the engine's own scrap of it, and answered with the piece's id (what the friend's copy is of).
		void ServeScrap(const Protocol::WorkshopRequest& a_request)
		{
			const ServingScope serving;
			const auto facts = FactsOf(a_request);
			if (const auto why = SharedWorkshop::Refusal(a_request.op, facts)) {
				Answer(a_request, *why, 0);
				return;
			}
			const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			if (!target || !bench) {
				Answer(a_request, Protocol::WorkshopAnswer::Why::kNoSuchPiece, 0);
				return;
			}
			const auto base = target->GetObjectReference();
			Trace::Mark(Trace::MarkId::kWsServe, a_request.target, a_request.op);
			LinkLoose(*target, *bench);
			const auto steps = IsWire(base) ? RemoveWire(*target, *bench) : ScrapPiece(*target, *bench);
			const bool gone = target->IsDisabled() || target->IsDeleted();
			REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X} scrapped for player {}'s request {}: {}{}", a_request.target, base ? base->GetFormID() : 0, a_request.workshop,
				a_request.playerId, a_request.seq, steps, gone ? "" : " (the engine left it standing)");
			Answer(a_request, gone ? Protocol::WorkshopAnswer::Why::kApplied : Protocol::WorkshopAnswer::Why::kFailed, gone ? a_request.target : 0);
		}

		// How many of this base the workbench's stored list holds (what the build menu shows as stored, placed again free).
		std::uint32_t StoredCount(const RE::TESObjectREFR& a_bench, std::uint32_t a_base)
		{
			const auto data = WorkshopDataOf(&a_bench);
			if (!data || a_base == 0) {
				return 0;
			}
			std::uint32_t count = 0;
			for (const auto entry : data->deletedItems) {
				if (entry && entry->formID == a_base) {
					count += entry->count;
				}
			}
			return count;
		}

		// The engine's own store of our piece (Workshop::DestroyItem with its store flag, 1.11.240: it adds the piece's base to the
		// current workbench's stored list, takes the piece off the grids and destroys the wires strung to it, puts a container's
		// contents in the workbench, unlinks it, recounts the bench, notifies ItemDestroyedEvent, takes it out of the budget and
		// deletes it), as SharedWorkshop::STORE_STEPS has it: inside the bench scope (the stored list, the grids and the recount
		// are workshop mode's current workbench's) and the budget scope, quiet (the sound is the friend's). Its destroyed events
		// run our DestroyedSink inside the call: the piece and its wires are reported scrapped, so the friends' copies go. Before
		// it, as the engine's own store does before the same call: a terminal's holotape is taken out and given to our player
		// (FIND_AND_REMOVE_HOLOTAPE; nothing for any other piece), or it would be deleted with the terminal. What ran.
		std::string StorePiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench)
		{
			using EjectFn = void (*)(RE::TESObjectREFR&);
			static REL::Relocation<DestroyFn> destroy{ DESTROY_ITEM };
			static REL::Relocation<EjectFn>   ejectHolotape{ FIND_AND_REMOVE_HOLOTAPE };
			const auto                        player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->parentCell) {
				return "(no player cell)";
			}
			Gifts::ContainerGoing(a_ref.GetFormID());  // our copies of the gifts in it leave it first
			std::string log;
			{
				BenchScope bench{ a_bench };
				log += SharedWorkshop::Name(SharedWorkshop::StoreStep::kBench);
				BudgetScope totals{ a_bench };
				log += std::format(" {}", SharedWorkshop::Name(SharedWorkshop::StoreStep::kBudget));
				RE::Workshop::ContextData        context{ player };
				RE::NiPointer<RE::TESObjectREFR> target{ &a_ref };  // held across both calls
				ejectHolotape(a_ref);
				const HighlightOff highlightOff{ a_ref };  // the engine's own store does it in the box's Yes, not in the call below
				log += std::format(" {}", SharedWorkshop::Name(SharedWorkshop::StoreStep::kHolotape));
				destroy(context, target, true, false, true);
				log += std::format(" {}", SharedWorkshop::Name(SharedWorkshop::StoreStep::kStore));
			}
			gridNamedFrame = ~0ull;  // the grids changed
			++storesServed;
			return log;
		}

		// A friend's store of one of our pieces: checked again now (the piece may have gone, or be in the host's hands since the
		// request came; the engine's own store test asked of it), then the engine's own store of it, and answered with the piece's
		// id (what the friend's copy is of). Done when the destroyed event named the piece (the engine deletes a created piece
		// deferred, so disabled or deleted alone would miss it); the stored list's count of its base is logged before and after.
		void ServeStore(const Protocol::WorkshopRequest& a_request)
		{
			const ServingScope serving;
			const auto facts = FactsOf(a_request);
			if (const auto why = SharedWorkshop::Refusal(a_request.op, facts)) {
				Answer(a_request, *why, 0);
				return;
			}
			const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			if (!target || !bench) {
				Answer(a_request, Protocol::WorkshopAnswer::Why::kNoSuchPiece, 0);
				return;
			}
			const auto base = target->GetObjectReference();
			const auto baseId = BaseIdOf(*target);  // (a templated turret: the turret workshop mode built)
			const auto before = StoredCount(*bench, baseId);
			destroyedHere = 0;
			// A wire has no stored entry to make (nothing makes it, and nothing is yielded): a store of one is the engine's scrap of it,
			// RemoveWire (its ends, the grids and the budget).
			Trace::Mark(Trace::MarkId::kWsServe, a_request.target, a_request.op);
			LinkLoose(*target, *bench);
			const auto steps = IsWire(base) ? RemoveWire(*target, *bench) : StorePiece(*target, *bench);
			const auto after = StoredCount(*bench, baseId);
			const bool gone = destroyedHere == a_request.target || target->IsDisabled() || target->IsDeleted();
			REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X} stored for player {}'s request {}: {} | stored {} -> {}{}", a_request.target, baseId, a_request.workshop,
				a_request.playerId, a_request.seq, steps, before, after, gone ? "" : " (the engine left it standing)");
			Answer(a_request, gone ? Protocol::WorkshopAnswer::Why::kApplied : Protocol::WorkshopAnswer::Why::kFailed, gone ? a_request.target : 0);
		}

		// Whether an actor uses the furniture or has it reserved: a settler asleep in the bed, someone on their way to the
		// chair, our own player sitting in it. The engine's own reads of the reference's furniture markers
		// (Equipment::FrameUseOf: TESObjectREFR::GetMarkerUser for every enabled marker, HasUsersOtherThan), and what our
		// player's process says it sits in. False for anything that is no furniture. The main thread.
		bool FurnitureInUse(RE::TESObjectREFR& a_ref)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto middle = player && player->currentProcess ? player->currentProcess->middleHigh : nullptr;
			if (const auto occupied = middle ? middle->occupiedFurniture.get() : nullptr; occupied && occupied.get() == &a_ref) {
				return true;
			}
			const auto use = Equipment::FrameUseOf(&a_ref);
			return use.used > 0 || use.othersThanPlayer;
		}

		// What the host's game asks of its own reference before a move (SharedMove::Target): only of one of the workbench's own
		// pieces that is no actor, as the scrap's and the store's tests are (a settler is linked to the bench like a piece).
		// Each is a read: the form id; the engine's Accept test; TESObjectREFR::CanBeMoved (true for any reference made in
		// the game, and for a pre-placed one by its base's kind: the engine's grab marks one that fails it before it moves
		// it, which a move for a friend never does); the scrap's and the store's own tests; the furniture markers.
		SharedMove::Target TargetOf(RE::TESObjectREFR& a_target)
		{
			SharedMove::Target target;
			target.builtHere = Protocol::IsRuntimeRef(a_target.GetFormID());
			target.canSelect = EngineCanSelect(a_target);
			target.canBeMoved = a_target.CanBeMoved();
			target.canScrap = CanScrap(a_target);
			target.canStore = EngineCanStore(a_target);
			target.inUse = FurnitureInUse(a_target);
			return target;
		}

		std::string TargetText(const SharedMove::Target& a_target)
		{
			return std::format("target={} builtHere={} canSelect={} canBeMoved={} canScrap={} canStore={} inUse={}", SharedMove::Name(SharedMove::JudgeTarget(a_target)),
				a_target.builtHere, a_target.canSelect, a_target.canBeMoved, a_target.canScrap, a_target.canStore, a_target.inUse);
		}

		// Whether a piece standing on the one being moved can go along: it is one of the workbench's own pieces the host's
		// engine would itself let a player move (the target tests, no furniture in use), no copy, no wire, nothing snapped
		// to it for power, its 3D in, not held, and the cell it ends up in is loaded. a_from and a_to: where the moved piece stood and
		// is asked to stand.
		bool CanCarry(RE::TESObjectREFR& a_child, const RE::TESObjectREFR* a_bench, const SharedMove::Transform& a_from, const SharedMove::Transform& a_to)
		{
			if (!a_bench || a_child.IsDeleted() || a_child.IsDisabled() || !a_child.Get3D() || InHostsHands(a_child) || IsCopy(&a_child) || IsWire(a_child.GetObjectReference()) ||
				BenchOf(a_child) != a_bench || HasSnappedPower(a_child)) {
				return false;
			}
			if (SharedMove::JudgeTarget(TargetOf(a_child)) != SharedMove::TargetRule::kMovable) {
				return false;
			}
			return CellReadyFor(a_child, SharedMove::Carried(TransformOf(a_child), a_from, a_to));
		}

		// Whether what our player holds in workshop mode hangs on this piece: a held piece one wire away, or a wire being strung to
		// it. The move takes the piece's wires off and strings them again to where their other ends stand, and the engine's own
		// put-down strings the held piece's again too: never both at once.
		bool TiedToHeld(RE::TESObjectREFR& a_piece)
		{
			const auto held = PlacementNow().Holds() ? PlacementRef() : nullptr;
			if (!held || held.get() == &a_piece) {
				return false;
			}
			const auto endsAt = [](const RE::TESObjectREFR& a_wire, const RE::TESObjectREFR* a_end) {
				return std::ranges::any_of(EndsOf(a_wire), [&](const auto& a_one) { return a_one.get() == a_end; });
			};
			if (IsWire(held->GetObjectReference())) {
				static REL::Relocation<RE::ObjectRefHandle*> firstEnd{ WIRE_FIRST_END };
				static REL::Relocation<RE::ObjectRefHandle*> secondEnd{ WIRE_TARGET };
				return firstEnd->get().get() == &a_piece || secondEnd->get().get() == &a_piece || endsAt(*held, &a_piece);
			}
			return std::ranges::any_of(WiresOf(a_piece), [&](const auto& a_wire) { return endsAt(*a_wire, held.get()); }) ||
			       std::ranges::any_of(WiresOf(*held), [&](const auto& a_wire) { return endsAt(*a_wire, &a_piece); });
		}

		// What a move asks of our piece and of where it is to go, besides SharedWorkshop::Facts (SharedMove::Refusal). a_atBench:
		// the target is one of the workbench's own pieces (SharedWorkshop::Facts::targetAtBench).
		SharedMove::MoveFacts MoveFactsOf(const Protocol::WorkshopRequest& a_request, bool a_atBench)
		{
			SharedMove::MoveFacts facts;
			const auto            bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			const auto            target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
			const auto            placement = PlacementNow();
			facts.hostHolds = placement.Holds();
			const RE::NiPoint3 at{ a_request.position[0], a_request.position[1], a_request.position[2] };
			if (target && !target->IsDeleted()) {
				const auto base = target->GetObjectReference();
				facts.targetPicked = placement.handle != 0 && placement.handle == target->GetHandle().get_handle();
				facts.actor = target->As<RE::Actor>() != nullptr || (base && base->As<RE::TESNPC>() != nullptr);
				if (a_atBench && !NoTurretActor(*target)) {
					// A turret passes the tests. The engine's would let an armor rack pass too: it stays where its builder put it,
					// like any actor but a turret (no target: refused as no workshop item).
					facts.target = TargetOf(*target);
				}
				facts.power = IsPowerPieceRef(*target) || TiedToPower(*target);
				facts.snappedPower = HasSnappedPower(*target);
				facts.tiedToHeld = TiedToHeld(*target);
				facts.stacked = HasStackChildren(*target);
				if (facts.stacked && a_atBench) {
					const auto here = TransformOf(*target);
					const auto there = SharedMove::Asked(a_request, here.scale);
					// A move that tilts the piece cannot carry what stands on it (Carried turns the heading only).
					facts.childrenRefused = std::fabs(there.rotation[0] - here.rotation[0]) > 0.01f || std::fabs(there.rotation[1] - here.rotation[1]) > 0.01f;
					const auto below = StackDescendants(*target);
					facts.stackChildren = below.size();
					for (const auto& child : below) {
						facts.childHeld = facts.childHeld || InHostsHands(*child);
						facts.tiedToHeld = facts.tiedToHeld || TiedToHeld(*child);
						facts.childrenRefused = facts.childrenRefused || !CanCarry(*child, bench, here, there);
					}
				}
				facts.cellReady = CellReadyFor(*target, SharedMove::Asked(a_request, 1.0f));
			}
			facts.inReach = bench && bench->data.location.GetDistance(at) <= BUILD_REACH;
			facts.inArea = facts.inReach && InBuildArea(*bench, at);
			return facts;
		}

		// Workshop mode's "new item mode" byte set to 1 (a piece moved, not a new one) for the move of a piece of ours, and put
		// back after: MakeReferenceStatic then takes its moved branch (no scripts started again, no loaded event, no initial
		// power state). It is 1 already unless the host has a new piece's ghost in hand (0), which must find it 0 again: the general
		// pick would take the ghost's place with the piece under the crosshair (+3820F0, 2194909). Nothing reads it in between. The
		// pick, the placement update (+37E6A0, from the job +BD5660, 2227555) and the menu's keys (the input poll +C34EB0,
		// 2228927, from the jobs +BD65A0, 2227608, and +BD6850, 2227611) all run inside Main::Update, which waits for its jobs
		// (+BD51C0, 2227538), and our frame runs outside it.
		struct MovedItemScope
		{
			std::uint8_t* byte;
			std::uint8_t  before;

			MovedItemScope()
			{
				static REL::Relocation<std::uint8_t*> moving{ MOVING_ITEM };
				byte = moving.get();
				before = *byte;
				*byte = 1;
			}

			~MovedItemScope() { *byte = before; }

			MovedItemScope(const MovedItemScope&) = delete;
			MovedItemScope& operator=(const MovedItemScope&) = delete;
		};

		// The engine's drop of a moved piece on a piece of ours, as SharedMove::Move drives it.
		struct MoveEngine
		{
			RE::TESObjectREFR&    ref;
			RE::TESObjectREFR&    bench;
			SharedMove::Transform to;
			std::string           log;
			std::vector<StrungWire> strung;  // the wires taken off for the move (kPowerOut), strung again after it (kPowerIn)

			BenchScope     Bench() { return BenchScope{ bench }; }
			MovedItemScope Moving() { return MovedItemScope{}; }

			void Do(SharedMove::MoveStep a_step)
			{
				using ref_t = void (*)(RE::TESObjectREFR&);
				using furniture_t = void (*)(RE::TESObjectREFR&, bool);
				using navmesh_t = void (*)(RE::TESObjectREFR*, bool);
				using source_t = RE::BSTEventSource<RE::Workshop::ItemMovedEvent>* (*)();
				static REL::Relocation<ref_t>            makeStatic{ MAKE_REFERENCE_STATIC };
				static REL::Relocation<furniture_t>      furniture{ SET_FURNITURE_USED };
				static REL::Relocation<navmesh_t>        navmesh{ UPDATE_DYNAMIC_NAVMESH };
				static REL::Relocation<ref_t>            recount{ RECALCULATE_RESOURCES };
				static REL::Relocation<source_t>         source{ MOVED_EVENT_SOURCE };
				const auto                                 actor = ref.As<RE::Actor>();
				static REL::Relocation<RE::BGSKeyword**> stack{ STACK_KEYWORD };
				log += std::format("{}{}", log.empty() ? "" : " ", SharedMove::Name(a_step));
				switch (a_step) {
				case SharedMove::MoveStep::kPowerOut: {
					strung = PowerOff(ref, bench);
					log += std::format("({} wires)", strung.size());
					break;
				}
				case SharedMove::MoveStep::kPowerIn:
					if (!PowerOn(ref, bench, strung)) {
						log += "(no workshop data)";
					}
					strung.clear();
					break;
				case SharedMove::MoveStep::kFurnitureTaken:
					furniture(ref, true);
					break;
				case SharedMove::MoveStep::kStackLink:
					if (*stack && ref.GetLinkedRef(*stack)) {
						ref.SetLinkedRef(nullptr, *stack);
						log += "(unlinked)";
					}
					break;
				case SharedMove::MoveStep::kTransform:
					ref.SetLocationOnReference({ to.position[0], to.position[1], to.position[2] });
					ref.SetAngleOnReference({ to.rotation[0], to.rotation[1], to.rotation[2] });
					if (actor) {
						actor->SetPosition({ to.position[0], to.position[1], to.position[2] }, true);  // a turret: its character controller too
					}
					ref.Update3DPosition(true);
					break;
				case SharedMove::MoveStep::kStatic:
					if (actor) {
						log += "(actor: no havok body to make static)";
						IntoItsCell(ref);  // the hand-over MakeReferenceStatic makes for every other piece
						break;
					}
					makeStatic(ref);
					break;
				case SharedMove::MoveStep::kFurnitureFree:
					furniture(ref, false);
					break;
				case SharedMove::MoveStep::kMovedEvent:
					if (const auto events = source()) {
						RE::Workshop::ItemMovedEvent event{ RE::NiPointer<RE::TESObjectREFR>{ &bench }, RE::NiPointer<RE::TESObjectREFR>{ &ref } };
						events->Notify(event);
					} else {
						log += "(no event source)";
					}
					break;
				case SharedMove::MoveStep::kNavmesh:
					navmesh(&ref, true);
					break;
				case SharedMove::MoveStep::kResources:
					recount(bench);
					break;
				}
			}
		};

		// Moves a piece of ours there with the engine's steps (SharedMove::MOVE_STEPS); what ran. The moved event among them
		// runs our own MovedSink, which reports the piece to every game as it does a move of the host's own.
		// The steps for one piece: the power steps only for one on a grid or with power links, no stack link cleared for one that is
		// carried with the piece it stands on.
		std::string MoveOne(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, const SharedMove::Transform& a_to, bool a_carried)
		{
			const RE::NiPointer<RE::TESObjectREFR> held{ &a_ref };  // across every step
			const bool                             power = TiedToPower(a_ref);
			MoveEngine                             engine{ a_ref, a_bench, a_to, {}, {} };
			SharedMove::Move(engine, a_carried ? (power ? std::span<const SharedMove::MoveStep>{ SharedMove::CARRIED_POWER_STEPS } : std::span<const SharedMove::MoveStep>{ SharedMove::CARRIED_STEPS }) :
			                                     (power ? std::span<const SharedMove::MoveStep>{ SharedMove::POWER_MOVE_STEPS } : std::span<const SharedMove::MoveStep>{ SharedMove::MOVE_STEPS }));
			return engine.log;
		}

		// Moves a piece of ours there with the engine's steps (SharedMove::MOVE_STEPS and its power variants); what ran. The moved
		// event among them runs our own MovedSink, which reports the piece to every game as it does a move of the host's own. Every
		// piece standing on it goes with it and stays standing on it (SharedMove::Carried), each with the same steps: the engine's
		// own grab carries a stack along, which the refusal checked could be done for all (CanCarry).
		std::string MovePiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, const SharedMove::Transform& a_to)
		{
			const auto from = TransformOf(a_ref);
			const auto below = StackDescendants(a_ref);
			std::vector<SharedMove::Transform> before;
			for (const auto& child : below) {
				before.push_back(TransformOf(*child));
			}
			const HighlightOff highlightOff{ a_ref, below };
			auto log = MoveOne(a_ref, a_bench, a_to, false);
			for (std::size_t i = 0; i < below.size(); ++i) {
				log += std::format(" | carried {:08X}: {}", below[i]->GetFormID(), MoveOne(*below[i], a_bench, SharedMove::Carried(before[i], from, a_to), true));
			}
			++movesServed;
			return log;
		}

		// A friend's move refused: the facts it was refused on, said (as the request comes, OnRequest, or as it is served).
		void LogMoveRefused(const Protocol::WorkshopRequest& a_request, const SharedMove::MoveFacts& a_move)
		{
			REX::INFO("WorkshopSync: the move of our {:08X} for player {}'s request {} refused (hostHolds={} tied={} picked={} actor={} power={} stacked={} inArea={} inReach={} cellReady={} {})",
				a_request.target, a_request.playerId, a_request.seq, a_move.hostHolds, a_move.tiedToHeld, a_move.targetPicked, a_move.actor, a_move.power, a_move.stacked, a_move.inArea, a_move.inReach,
				a_move.cellReady, TargetText(a_move.target));
		}

		// A friend's move of one of our pieces: checked again now (the piece may have gone, or be in the host's hands, or wired
		// since the request came), then moved, and answered with the piece's id once it stands where the request put it. False:
		// not yet, what the host holds hangs on the piece (SharedMove::Waits), asked again the next frame. a_waited: since it came.
		bool ServeMove(const Protocol::WorkshopRequest& a_request, Clock::duration a_waited)
		{
			const ServingScope serving;
			const auto facts = FactsOf(a_request);
			const auto move = MoveFactsOf(a_request, facts.targetAtBench);
			if (SharedMove::Waits(facts, move, a_waited)) {
				return false;
			}
			if (const auto why = SharedMove::Refusal(facts, move)) {
				LogMoveRefused(a_request, move);
				Answer(a_request, *why, 0);
				return true;
			}
			const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			if (!target || !bench) {
				Answer(a_request, Protocol::WorkshopAnswer::Why::kNoSuchPiece, 0);
				return true;
			}
			const auto from = TransformOf(*target);
			const auto fromCell = CellIdOf(*target);
			const auto asked = SharedMove::Asked(a_request, from.scale);
			LinkLoose(*target, *bench);
			const auto steps = MovePiece(*target, *bench, asked);
			const auto now = TransformOf(*target);
			const bool arrived = SharedMove::Arrived(now, asked);
			REX::INFO("WorkshopSync: our {:08X} at workbench {:08X} moved for player {}'s request {} from {} to {}: {} | cell {:08X} -> {:08X}{}", a_request.target, a_request.workshop,
				a_request.playerId, a_request.seq, PlaceText(from), PlaceText(asked), steps, fromCell, CellIdOf(*target), arrived ? std::string{} : std::format(" (it stands at {})", PlaceText(now)));
			Answer(a_request, arrived ? Protocol::WorkshopAnswer::Why::kApplied : Protocol::WorkshopAnswer::Why::kFailed, arrived ? a_request.target : 0);
			return true;
		}

		// ---- A friend's repair of one of our pieces (WorkshopDamage.h) ------------------------------------

		// An applied answer names the piece repaired (no applied answer that names nothing decodes); a refusal names nothing.
		void AnswerRepair(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why)
		{
			const bool applied = a_why == Protocol::WorkshopAnswer::Why::kApplied;
			if (waitedRefusals.Said(a_request, a_why)) {
				SendAnswer(a_request, a_why, 0);
				return;
			}
			waitedRefusals.Note(a_request, a_why);
			++(applied ? requestsServed : requestsRefused);
			if (applied || a_why == Protocol::WorkshopAnswer::Why::kFailed) {
				served.Ran(a_request, a_why, applied ? a_request.target : 0);  // asked again, it is answered so: paid once
			}
			REX::INFO("WorkshopSync: player {}'s request {} (repair) at workbench {:08X}: {}{}", a_request.playerId, a_request.seq, a_request.workshop, Protocol::Name(a_why),
				applied ? std::format(", repaired {:08X}", a_request.target) : std::string{});
			if (answersLost) {
				REX::INFO("WorkshopSync: player {}'s request {} answered, the answer not sent (wsmode lose: a lost answer)", a_request.playerId, a_request.seq);
				return;
			}
			SendAnswer(a_request, a_why, applied ? a_request.target : 0);
		}

		// What builds a piece (the engine's own lookup: read-only, null if nothing does).
		RE::BGSConstructibleObject* RecipeOf(RE::TESObjectREFR& a_piece)
		{
			using func_t = RE::BGSConstructibleObject* (*)(RE::TESObjectREFR*);
			static REL::Relocation<func_t> getRecipe{ WORKSHOP_GET_RECIPE };
			return a_piece.GetObjectReference() ? getRecipe(&a_piece) : nullptr;
		}

		WorkshopDamage::Facts RepairFactsOf(const Protocol::WorkshopRequest& a_request)
		{
			WorkshopDamage::Facts facts;
			const auto            bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			const auto            target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
			facts.benchKnown = IsWorkbenchAnchor(bench);
			facts.hostOwned = facts.benchKnown && HostsBench(bench);
			facts.benchOpened = facts.benchKnown && WorkshopDataOf(bench) != nullptr;
			facts.editAllowed = WaitingServed::MayEdit(a_request, EditAllowed()) && repairsOn;
			// As for a scrap, though the engine's repair reads the workbench off the piece: nothing of ours is tried on one
			// settlement while the host's workshop mode is busy at another.
			facts.otherBenchOpen = OpenMenus::Open(OpenMenus::Menu::kWorkshop) && OpenBench() != 0 && OpenBench() != a_request.workshop;
			facts.targetKnown = target && !target->IsDeleted() && !target->IsDisabled();
			// Only a piece built (made at runtime): one the settlement came with (a plugin's) is the destructibles sync's, whose
			// copies in other games never mend, so a repair of it here would leave the games apart.
			facts.targetAtBench = facts.targetKnown && bench && target != bench && Protocol::IsRuntimeRef(target->GetFormID()) && AtBench(*target, *bench) && !IsCopy(target) &&
			                      !IsWorkbenchAnchor(target) && !IsWire(target->GetObjectReference());
			// Of actors only a turret (Repairable), and only what a recipe builds: the cost is read from it. The engine fills the map GetRecipe reads once the game's data is loaded
			// (and again at each game reset), not when workshop mode first runs: a host who just launched can price a repair.
			facts.targetRepairable = facts.targetAtBench && WorkshopDamage::Repairable(true, RecipeOf(*target) != nullptr, target->As<RE::Actor>() != nullptr, TurretOf(*target) != nullptr);
			facts.targetLoaded = facts.targetKnown && target->Get3D() != nullptr;  // the repair loads the model again and resets its animation
			facts.targetHeld = facts.targetKnown && InHostsHands(*target);
			facts.damaged = facts.targetKnown && NeedsRepair(*target);
			// Where to ask whether the settlement is loaded: at the piece, or, with the piece gone, at the workbench (so a gone
			// piece is answered "no such piece", not "not loaded").
			const RE::TESObjectREFR* at = facts.targetKnown ? target : facts.benchKnown ? bench : nullptr;
			Protocol::WorkshopItem   spot;
			spot.workshop = a_request.workshop;
			if (at) {
				spot.position[0] = at->data.location.x;
				spot.position[1] = at->data.location.y;
				spot.position[2] = at->data.location.z;
			}
			EngineWorld world;
			facts.benchLoaded = facts.benchKnown && world.Loaded(spot);
			return facts;
		}

		// A friend's repair request, as it comes (OnRequest): refused at once when it can't be, else done at the next frame.
		void TakeRepair(const Protocol::WorkshopRequest& a_request)
		{
			if (const auto why = WorkshopDamage::Refusal(RepairFactsOf(a_request))) {
				if (*why == Protocol::WorkshopAnswer::Why::kBenchUnopened && unopenedTold.insert(a_request.workshop).second) {
					Hud::Notify(Text::Get("workshop.shared.host_open_bench_repair"));  // as for a build: the host opens the workshop once
				}
				AnswerRepair(a_request, *why);
				return;
			}
			if (making.size() >= SharedWorkshop::MAX_PENDING) {
				AnswerRepair(a_request, Protocol::WorkshopAnswer::Why::kHostBusy);
				return;
			}
			making.push_back({ a_request, {}, Clock::now() });
		}

		float RepairMult()
		{
			const auto settings = RE::GameSettingCollection::GetSingleton();
			const auto setting = settings ? settings->GetSetting("fWorkshopRepairComponentMult") : nullptr;
			return setting && setting->GetType() == RE::Setting::SETTING_TYPE::kFloat ? setting->GetFloat() : 0.1f;
		}

		// What the workbench holds, as the cost rules read it: each item's count over its stacks, and for junk the components
		// one of it scraps into. a_looseOf: the loose item of every component seen, in the junk and in the cost.
		std::vector<WorkshopDamage::Held> BenchHolds(RE::TESObjectREFR& a_bench, const std::vector<WorkshopDamage::Cost>& a_cost, std::map<std::uint32_t, std::uint32_t>& a_looseOf)
		{
			const auto loose = [&](RE::TESForm* a_form) {
				if (const auto component = a_form ? a_form->As<RE::BGSComponent>() : nullptr) {
					a_looseOf[component->GetFormID()] = component->scrapItem ? component->scrapItem->GetFormID() : 0;
				}
			};
			for (const auto& line : a_cost) {
				loose(RE::TESForm::GetFormByID(line.form));
			}
			std::vector<WorkshopDamage::Held> out;
			const auto                        list = a_bench.inventoryList;
			if (!list) {
				return out;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& item : list->data) {
				if (!item.object) {
					continue;
				}
				WorkshopDamage::Held held;
				held.item = item.object->GetFormID();
				for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
					held.count += stack->count;
				}
				if (const auto misc = item.object->As<RE::TESObjectMISC>(); misc && misc->componentData) {
					for (auto& part : *misc->componentData) {
						if (part.first && part.second.i > 0) {
							held.parts.emplace_back(part.first->GetFormID(), part.second.i);
							loose(part.first);
						}
					}
				}
				if (held.count > 0) {
					out.push_back(std::move(held));
				}
			}
			return out;
		}

		// A payment's changes done to the workbench (takes first, then the spare parts put back loose). What was done.
		std::string PayFromBench(RE::TESObjectREFR& a_bench, const WorkshopDamage::Payment& a_payment)
		{
			std::string log;
			for (const auto& [item, count] : a_payment.changes) {
				const auto object = RE::TESForm::GetFormByID<RE::TESBoundObject>(item);
				if (!object || count == 0) {
					continue;
				}
				const auto n = static_cast<std::int32_t>((std::min<std::int64_t>)(count < 0 ? -count : count, 0x7FFFFFFF));
				if (count < 0) {
					RE::TESObjectREFR::RemoveItemData data{ object, n };
					a_bench.RemoveItem(data);
				} else {
					a_bench.AddObjectToContainer(object, {}, n, nullptr, RE::ITEM_REMOVE_REASON::kNone);
				}
				log += std::format("{}{}{} of {:08X}", log.empty() ? "" : ", ", count < 0 ? "-" : "+", n, item);
			}
			return log.empty() ? std::string{ "nothing" } : log;
		}

		// What a piece's repair costs (each line of its recipe times fWorkshopRepairComponentMult, one at least) and how this
		// workbench would pay it (none: it can't).
		struct RepairBill
		{
			std::vector<WorkshopDamage::Cost>      cost;
			std::map<std::uint32_t, std::uint32_t> looseOf;  // each component's loose item
			std::optional<WorkshopDamage::Payment> payment;
		};

		RepairBill BillOf(const RE::BGSConstructibleObject& a_recipe, RE::TESObjectREFR& a_bench)
		{
			RepairBill                        bill;
			std::vector<WorkshopDamage::Cost> lines;
			if (a_recipe.requiredItems) {
				for (auto& line : *a_recipe.requiredItems) {
					if (line.first && line.second.i > 0) {
						lines.push_back({ line.first->GetFormID(), static_cast<std::uint32_t>(line.second.i) });
					}
				}
			}
			bill.cost = WorkshopDamage::RepairCost(lines, RepairMult());
			const auto holds = BenchHolds(a_bench, bill.cost, bill.looseOf);
			bill.payment = WorkshopDamage::Pay(holds, bill.cost, bill.looseOf);
			return bill;
		}

		// A friend's repair of one of our pieces: checked again now, the cost worked out as workshop mode's Repair does (each
		// line of the piece's recipe times fWorkshopRepairComponentMult, one at least) and taken from this workbench alone
		// (the shared pile: never the host's pockets, and never a friend's), then the engine's own repair of the piece.
		// Nothing is taken unless all of it can be, and nothing is kept for a piece the engine left wrecked. The mended piece
		// is told to the friends as any damage is (SendDamage).
		void ServeRepair(const Protocol::WorkshopRequest& a_request)
		{
			MainThread::Assert("WorkshopSync::ServeRepair");
			const ServingScope serving;
			if (const auto why = WorkshopDamage::Refusal(RepairFactsOf(a_request))) {
				AnswerRepair(a_request, *why);
				return;
			}
			const RE::NiPointer<RE::TESObjectREFR> target{ SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target) };
			const RE::NiPointer<RE::TESObjectREFR> bench{ SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop) };
			if (!target || !bench) {
				AnswerRepair(a_request, Protocol::WorkshopAnswer::Why::kNoSuchPiece);
				return;
			}
			const auto recipe = RecipeOf(*target);
			if (!recipe) {
				AnswerRepair(a_request, Protocol::WorkshopAnswer::Why::kNotWorkshopItem);
				return;
			}
			const auto  bill = BillOf(*recipe, *bench);
			const auto& cost = bill.cost;
			const auto& payment = bill.payment;
			const auto  base = target->GetObjectReference();
			if (!payment) {
				++repairsUnpaid;
				std::string wanted;
				for (const auto& line : cost) {
					wanted += std::format("{}{} of {:08X}", wanted.empty() ? "" : ", ", line.count, line.form);
				}
				REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X} not repaired for player {}'s request {}: the workbench lacks the cost ({})", a_request.target,
					base ? base->GetFormID() : 0, a_request.workshop, a_request.playerId, a_request.seq, wanted);
				AnswerRepair(a_request, Protocol::WorkshopAnswer::Why::kNoMaterials);
				return;
			}
			LinkLoose(*target, *bench);  // the engine's repair reads the workbench off the piece
			const auto paid = PayFromBench(*bench, *payment);
			Storage::BenchChanged(a_request.workshop);
			using repair_t = void (*)(RE::TESObjectREFR&);
			static REL::Relocation<repair_t> repair{ WORKSHOP_REPAIR };
			{
				const HighlightOff highlightOff{ *target };  // the repair may give the piece another 3D than the outline holds
				repair(*target);
			}
			if (const auto turret = TurretOf(*target); turret && TurretIsDown(*turret) && !TurretIsGone(*turret)) {
				// The engine's repair raises a turret it finds essential-down or unconscious; one at no health otherwise is healed here,
				// so a workbench that paid is never left with it down.
				REX::INFO("WorkshopSync: the engine's repair left our turret {:08X} down: healed", a_request.target);
				HealTurret(*turret);
			}
			const bool whole = !NeedsRepair(*target);
			// Workshop::Repair (+37DD40, ID 2194899) takes nothing itself and says nothing of how it went: a piece it left wrecked
			// is answered kFailed, and what was paid for it goes back to the workbench whole (WorkshopDamage::Refund).
			std::string refunded;
			if (!whole) {
				refunded = PayFromBench(*bench, WorkshopDamage::Refund(*payment));
				Storage::BenchChanged(a_request.workshop);
				++repairsRefunded;
			}
			++repairsServed;
			REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X} repaired for player {}'s request {}: paid {}{} | repaired{}", a_request.target,
				base ? base->GetFormID() : 0, a_request.workshop, a_request.playerId, a_request.seq, paid,
				payment->lost != 0 ? std::format(" ({} spare parts with no loose item lost)", payment->lost) : std::string{},
				whole ? std::string{} : std::format(" (the engine left it wrecked: refunded {})", refunded));
			AnswerRepair(a_request, whole ? Protocol::WorkshopAnswer::Why::kApplied : Protocol::WorkshopAnswer::Why::kFailed);
		}

		// A build or a wire waiting to be made (workshop mode open here, or the piece's 3D not there yet), or a scrap, a store
		// or a repair waiting to be done: made and answered when it may be, refused when it waited too long.
		void MakeRequests(Clock::time_point a_now)
		{
			if (making.empty() || answersHeld) {  // wsmode hold: taken, not made or answered yet
				return;
			}
			// The host building in workshop mode is the point: nothing of its workshop mode holds a finish off (the finish sets
			// the engine's new-item byte itself: NewItemScope).
			std::erase_if(making, [&](Making& a_making) {
				const auto& request = a_making.request;
				if (request.op == Protocol::WorkshopRequestOp::kScrap) {
					ServeScrap(request);  // one engine call, now (out of the request's handler)
					return true;
				}
				if (request.op == Protocol::WorkshopRequestOp::kStore) {
					ServeStore(request);
					return true;
				}
				if (request.op == Protocol::WorkshopRequestOp::kRepair) {
					ServeRepair(request);
					return true;
				}
				if (request.op == Protocol::WorkshopRequestOp::kMove) {
					return ServeMove(request, a_now - a_making.since);
				}
				const bool  wire = request.op == Protocol::WorkshopRequestOp::kWire;
				const auto  ref = wire ? RE::NiPointer<RE::TESObjectREFR>{} : a_making.ref.get();
				if (!wire && !ref) {
					Answer(request, Protocol::WorkshopAnswer::Why::kFailed, 0);
					return true;
				}
				switch (SharedWorkshop::Ready(wire || ref->Get3D() != nullptr, a_now - a_making.since)) {
				case SharedWorkshop::Readiness::kWait:
					return false;
				case SharedWorkshop::Readiness::kNoModel:
					if (ref) {
						Bury(*ref);
					}
					Answer(request, Protocol::WorkshopAnswer::Why::kFailed, 0);
					return true;
				case SharedWorkshop::Readiness::kReady:
					break;
				}
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(request.workshop);
				if (!bench) {
					if (ref) {
						Bury(*ref);
					}
					Answer(request, Protocol::WorkshopAnswer::Why::kBenchNotLoaded, 0);
					return true;
				}
				if (wire) {
					const ServingScope serving;
					const auto         facts = FactsOf(request);
					if (const auto why = SharedWorkshop::Refusal(request.op, facts)) {
						Answer(request, *why, 0);
						SayWireRefused(request, *why);
						return true;
					}
					Trace::Mark(Trace::MarkId::kWsServe, request.wireFrom, request.op);
					auto& from = *SaveGuard::LookUp<RE::TESObjectREFR>(request.wireFrom);
					auto& to = *SaveGuard::LookUp<RE::TESObjectREFR>(request.wireTo);
					LinkLoose(from, *bench);
					LinkLoose(to, *bench);
					const auto made = MakeWire(from, to, *bench);
					Answer(request, made ? Protocol::WorkshopAnswer::Why::kApplied : Protocol::WorkshopAnswer::Why::kFailed, made ? made->GetFormID() : 0);
					if (!made) {
						SayWireRefused(request, Protocol::WorkshopAnswer::Why::kFailed);
					}
					return true;
				}
				Trace::Mark(Trace::MarkId::kWsServe, ref->GetFormID(), request.op);
				const auto steps = FinishPiece(*ref, *bench, true);
				REX::INFO("WorkshopSync: {:08X} (base {:08X}) built for player {} at workbench {:08X}: {}", ref->GetFormID(), request.base, request.playerId, request.workshop, steps);
				Answer(request, Protocol::WorkshopAnswer::Why::kApplied, ref->GetFormID());
				return true;
			});
		}

		// What a 3D holds, for the wire count's log: its root's name and type, its geometries, and how many of those (and of the
		// nodes) are culled (NiAVObject's app-culled flag, which Budget::AddObject's walk skips).
		std::string Describe3D(RE::NiAVObject* a_root)
		{
			if (!a_root) {
				return "no 3D";
			}
			std::size_t nodes = 0, geometries = 0, culledNodes = 0, culledGeometries = 0;
			std::vector<RE::NiAVObject*> todo{ a_root };
			while (!todo.empty() && nodes + geometries < 4096) {
				const auto object = todo.back();
				todo.pop_back();
				if (object->IsGeometry()) {
					++geometries;
					culledGeometries += object->GetAppCulled();
				} else {
					++nodes;
					culledNodes += object->GetAppCulled();
				}
				if (const auto node = object->IsNode()) {
					for (const auto& child : node->children) {  // the array runs to its capacity: empty slots are null
						if (child) {
							todo.push_back(child.get());
						}
					}
				}
			}
			return std::format("root '{}' ({}) culled={}: {} nodes ({} culled), {} geometries ({} culled), bound radius {:.0f}", a_root->name.c_str() ? a_root->name.c_str() : "",
				a_root->GetRTTI() && a_root->GetRTTI()->GetName() ? a_root->GetRTTI()->GetName() : "?", a_root->GetAppCulled(), nodes, culledNodes, geometries, culledGeometries,
				a_root->worldBound.fRadius);
		}

		// The host's wires made for friends, counted in the budget once their spline is drawn (WIRE_SETTLE after they were
		// made, as the moved-wire check waits). Counted only when the budget's AddObject added something (its walk counts the
		// 3D's drawn geometry: a spline not built yet adds 0), else tried again each frame until WIRE_COUNT_GIVE_UP, then let
		// be with a warning that says what the 3D held (wiresUncounted).
		void CountWiresLater(Clock::time_point a_now)
		{
			if (wiresToCount.empty()) {
				return;
			}
			using ref_t = void (*)(RE::TESObjectREFR&);
			static REL::Relocation<ref_t>          budget{ BUDGET_ADD_OBJECT };
			static REL::Relocation<std::uint32_t*> triangles{ BUDGET_TRIANGLES };
			static REL::Relocation<std::uint32_t*> draws{ BUDGET_DRAWS };
			std::erase_if(wiresToCount, [&](const WireToCount& a_wire) {
				if (a_now - a_wire.since < WIRE_SETTLE) {
					return false;
				}
				const auto wire = a_wire.wire.get();
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_wire.bench);
				if (!wire || wire->IsDeleted() || !bench) {
					return true;
				}
				const bool giveUp = a_now - a_wire.since >= WIRE_COUNT_GIVE_UP;
				const auto root = wire->Get3D();
				if (!root) {
					if (giveUp) {
						++wiresUncounted;
						REX::WARN("WorkshopSync: our wire {:08X} for a friend has no 3D after {} s: not counted in workbench {:08X}'s budget", wire->GetFormID(),
							std::chrono::duration_cast<std::chrono::seconds>(WIRE_COUNT_GIVE_UP).count(), a_wire.bench);
					}
					return giveUp;
				}
				std::int64_t addedTriangles = 0, addedDraws = 0;
				{
					BudgetScope totals{ *bench };
					const auto  t0 = *triangles;
					const auto  d0 = *draws;
					budget(*wire);
					addedTriangles = static_cast<std::int64_t>(*triangles) - t0;
					addedDraws = static_cast<std::int64_t>(*draws) - d0;
				}
				if (addedTriangles == 0 && addedDraws == 0) {
					if (giveUp) {
						++wiresUncounted;
						REX::WARN("WorkshopSync: our wire {:08X} for a friend added nothing to workbench {:08X}'s budget in {} s (the budget's walk found no drawn geometry): {}",
							wire->GetFormID(), a_wire.bench, std::chrono::duration_cast<std::chrono::seconds>(WIRE_COUNT_GIVE_UP).count(), Describe3D(root));
					}
					return giveUp;
				}
				RecountBench(*bench);  // the power rating once more with the wire drawn (the rig saw the light powered late)
				++wiresCounted;
				REX::INFO("WorkshopSync: our wire {:08X} for a friend counted in workbench {:08X}'s budget after {} ms: triangles {:+}, draws {:+} ({})", wire->GetFormID(), a_wire.bench,
					std::chrono::duration_cast<std::chrono::milliseconds>(a_now - a_wire.since).count(), addedTriangles, addedDraws, Describe3D(root));
				return true;
			});
		}

		// Welcomed again after a link failure: the builds and wires it kept open (Requests::LinkLost) asked again as they were, by
		// their numbers. The host's game makes what it never heard of and answers again what it made already. A build whose piece
		// our player scrapped or stored while the game was out is not asked (they have its components back).
		void ResendAfterFailure(Clock::time_point a_now)
		{
			for (const auto& [seq, request] : requests.Resend(a_now)) {
				const auto pending = requests.Find(seq);
				if (pending && pending->op == Protocol::WorkshopRequestOp::kBuild && !pending->dropped) {
					const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(pending->piece);
					if (!ref || ref->IsDeleted() || ref->IsDisabled() || IsCopy(ref) || !StillPiece(*pending, *ref)) {
						requests.Take(seq);
						REX::INFO("WorkshopSync: request {} for our {:08X} is not asked again: the piece went while the link was down", seq, pending->piece);
						continue;
					}
				}
				PushShared(request);
				++requestsResent;
				if (pending && pending->reported) {
					++requestsReasked;
				}
				REX::INFO("WorkshopSync: request {} ({}) at workbench {:08X} asked again after the link failed{}", seq, Protocol::OpName(request.op), request.workshop,
					pending && pending->reported ? " (taken as refused before, ours kept: the host may have made it after all)" :
					pending && pending->dropped  ? " (its piece went at a save meanwhile: the host's copy comes if it makes it)" :
					                               "");
			}
			waitingAgain = waitingOwn.Again();  // (the server knows them by their numbers, and answers over the new link: WaitingFrame)
		}

		// The session's building has come after the welcome: our moves and scraps the link failure may have lost are sent (what
		// someone else changed meanwhile was dropped as it came: Apply), and the host is asked again for the scraps, stores,
		// moves and repairs whose pieces stand as they did.
		void ResendEdits(Clock::time_point a_now)
		{
			std::size_t over = 0;
			const auto  again = requests.ResendChecked(
                a_now,
                [](const SharedWorkshop::Pending& a_pending) {
					if (!HandsOver() || !sessionWords.Unchanged(ourId, a_pending.known ? a_pending.known->playerId : 0, a_pending.asked->target, a_pending.known)) {
						return false;
					}
					const auto ref = a_pending.piece != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.piece) : nullptr;
					return !ref || (!ref->IsDisabled() && !ref->IsDeleted());  // a settlement's own piece our player scrapped meanwhile
				},
                over);
			if (over > 0) {
				REX::INFO("WorkshopSync: {} requests not asked again after the link failed: their pieces were moved, scrapped or stored meanwhile, or the host runs none now", over);
			}
			sessionWords.Done();
			std::vector<WorkshopResend::Report> kept;
			{
				std::scoped_lock l{ outLock };
				kept = resends.Take();
			}
			std::size_t sent = 0;
			for (const auto& report : kept) {
				const auto& item = report.item;
				if (item.op == Protocol::WorkshopOp::kPlaced && !Protocol::IsShareableRef(item.refId)) {
					// One of ours that something else has the ID of now is gone; one built at the host's settlement while the link
					// was down is no piece of the session's (PutAway), unless it was kept as ours.
					const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(item.refId);
					if ((ref && (ref->IsDeleted() || BaseIdOf(*ref) != item.base || IsCopy(ref))) || (PutsAwayAt(item.workshop) && !keptOwnPieces.contains(item.refId))) {
						continue;
					}
				}
				const auto worldScrap = item.op == Protocol::WorkshopOp::kScrapped && Protocol::IsShareableRef(item.refId) ? item.refId : 0;
				std::scoped_lock l{ outLock };
				if (!outgoing.Push({ Protocol::Encode(item, Protocol::MessageType::kReportWorkshopItem), worldScrap, report })) {
					++dropped;
					continue;
				}
				++sent;
			}
			editsResent += static_cast<std::uint32_t>(sent);
			if (sent > 0) {
				REX::INFO("WorkshopSync: {} moves and scraps of ours the link failure may have lost sent again", sent);
			}
			// After our own reports: one of a piece moved first and then asked away comes to the host in that order.
			for (const auto& [seq, request] : again) {
				PushShared(request);
				++requestsResent;
				REX::INFO("WorkshopSync: request {} ({}) of {:08X} at workbench {:08X} asked again after the link failed: its piece stands as it did", seq, Protocol::OpName(request.op),
					request.target, request.workshop);
			}
		}

		// The game, as HiddenCopies sees it.
		struct HiddenEngine
		{
			HiddenCopies::Seen LookAt(const UsedIds::Reference& a_ref) const
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_ref.id) };
				if (!ref) {
					return HiddenCopies::Seen::kStands;  // its cell went: looked at again, should the player come back in time
				}
				if (ref->IsDeleted() || UsedIds::Of(a_ref.id, ref->GetHandle().get_handle()) != a_ref || !KeyOfCopy(a_ref.id)) {
					return HiddenCopies::Seen::kGone;
				}
				if (!ref->IsDisabled() || Held(*ref)) {
					return HiddenCopies::Seen::kStands;
				}
				if (retired.Has(a_ref.id, HandleOf(a_ref.id)) || Destructibles::TakenAwayByDamage(ref.get()) != Destructibles::TakenAway::kNo) {
					return HiddenCopies::Seen::kOurs;
				}
				return HiddenCopies::Seen::kHidden;
			}

			void Show(const UsedIds::Reference& a_ref) const
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_ref.id) };
				if (!ref) {
					return;
				}
				ref->Enable(false);
				++hiddenShown;
				if (hiddenShown <= 16) {
					REX::INFO("WorkshopSync: our copy {:08X} (base {:08X}) was switched off here after the host's game took it over (a mod's script, told it was scrapped): switched back on",
						a_ref.id, BaseIdOf(*ref));
				}
			}
		};

		// Every frame, in a session: the host's requests made, ours expired.
		void SharedFrame(Clock::time_point a_now, bool a_host)
		{
			hosting = a_host;
			admitsCopies.store(HandsOver());
			friendsGame.store(HostRules::InSession() && !a_host);
			{
				const auto carried = PlacementNow().editing ? PlacementRef() : nullptr;
				hostHands.Frame(carried ? carried->GetFormID() : 0, a_now);  // before any request is served
			}
			if (Serves()) {
				MakeRequests(a_now);
				CountWiresLater(a_now);
				for (const auto& line : waitedBuilt.Say(a_now)) {
					const auto name = RemotePlayers::NameOf(line.player);
					Hud::Notify(Text::Format("workshop.shared.host_built", { { "player", name.empty() ? std::string{ Text::Get("party.a_friend") } : name }, { "n", line.pieces } }));
					REX::INFO("WorkshopSync: player {} built {} pieces here while we were away: made now", line.player, line.pieces);
				}
			} else if (!making.empty()) {
				for (auto& item : making) {
					if (const auto ref = item.ref.get()) {
						Bury(*ref);
					}
				}
				making.clear();
			}
			if (std::exchange(resendDue, false)) {
				ResendAfterFailure(a_now);  // before any expires: their wait starts again now
			}
			if (catchUp.Done(a_now)) {
				ResendEdits(a_now);
			}
			for (const auto& [seq, pending] : requests.Expire(a_now)) {
				++answersLate;
				REX::WARN("WorkshopSync: request {} at workbench {:08X} got no answer in {} s (dropped on the way, or the host's game stuck): taken as refused", seq, pending.bench,
					std::chrono::duration_cast<std::chrono::seconds>(SharedWorkshop::ANSWER_WAIT).count());
				Answered(seq, pending.op, Protocol::WorkshopAnswer::Why::kNoAnswer, pending, {});
			}
			// Builds answered while the player held the piece: adopted once it is put down (or gone).
			std::erase_if(adoptLater, [&](const auto& a_later) { return Adopt(a_later.first, a_later.second); });
			ReleaseHeld(a_now, false, "kept back long enough");
			HiddenEngine hidden;
			hiddenCopies.Frame(hidden, a_now);
			GrabFrame(a_now);  // (SharedMove) the host's copy our player holds: its drop asked, its cancel not
			SettlersFrame(a_now);
			PlacedByPlayerFrame(a_now);
			PublishAsked(a_now);  // what the workshop keys' hooks (the UI's thread) may know of all that
		}

		// No grid of ours may name an in-session piece of ours that became the host's (adopted) or went (a wire taken off): one
		// that does is taken off again, and said. With the copy audit, before every save and every few seconds.
		void AuditStrays(std::string_view a_when)
		{
			if (madeHere.Empty()) {
				return;
			}
			PowerEngine engine;
			const auto  named = SharedWorkshop::Strays(engine.Grids(), madeHere.Ids(HandleOf));  // never a piece built since that has the ID of one gone
			for (const auto id : named) {
				++straysFound;
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(id);
				REX::WARN("WorkshopSync: {}: a grid of ours still names {:08X}, our piece the host's game took over (or our wire taken off): taken off again{}", a_when, id,
					ref ? "" : " (no reference under its ID now)");
				if (ref) {
					Unbuild(*ref, BenchOf(*ref), false);  // its budget was settled when it was adopted or taken off
				}
			}
		}

		// A piece of ours still waiting for the host's answer goes (a save, or leaving): told to its workbench's scripts as a
		// scrap (its settler freed), off our workshop and budget, and deleted.
		void DropPending(const SharedWorkshop::Pending& a_pending, const char* a_when)
		{
			const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.piece) };
			if (!ref || ref->IsDeleted() || IsCopy(ref.get()) || !StillPiece(a_pending, *ref)) {
				return;
			}
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.bench);
			NotifyDestroyed(bench ? bench : BenchOf(*ref), *ref);
			Unbuild(*ref, bench ? bench : BenchOf(*ref), true);
			// Buried with its record dropped, its id may name another form once it is gone: the destroyed event above took it
			// out of the workshop scripts, and Unbuild off the grids, so nothing of this game's names it any more.
			Bury(*ref);
			REX::INFO("WorkshopSync: {}: our {:08X}, still waiting for the host's answer, goes (the host's copy comes if it was built)", a_when, a_pending.piece);
		}

		// A build kept back whose components the shared pile couldn't pay (another player used them in the same moment) and
		// neither our stash nor our pockets hold: the piece goes from our game as a waiting piece does at a save, and its
		// request is closed unasked, so the host's game never builds it. Storage returns what was paid.
		BuildTakeBack TakeBackHeld(std::uint32_t a_piece)
		{
			MainThread::Assert("WorkshopSync::TakeBackBuild");
			const auto it = std::ranges::find(heldBuilds, a_piece, &HeldBuild::piece);
			if (it == heldBuilds.end()) {
				return BuildTakeBack::kKept;  // asked of the host already (or never kept back): it stands
			}
			const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_piece) };
			const auto held = requests.Find(it->request.seq);
			if (!ref || ref->IsDeleted() || IsCopy(ref.get()) || !held || held->dropped || !StillPiece(*held, *ref, it->request.base)) {
				return BuildTakeBack::kKept;  // gone already: SettleHeld closes its request
			}
			if (!WiresOf(*ref).empty()) {
				return BuildTakeBack::kKept;  // wired meanwhile: never pulled out from under a wire
			}
			if (Held(*ref)) {
				return BuildTakeBack::kLater;  // in the player's hands: once put down
			}
			const auto seq = it->request.seq;
			const auto benchId = it->request.workshop;
			heldBuilds.erase(it);
			SharedWorkshop::Pending pending;
			pending.op = Protocol::WorkshopRequestOp::kBuild;
			pending.piece = a_piece;
			pending.bench = benchId;
			// Its request stays open until the piece is gone: the destroyed event DropPending sends reaches our own sink at
			// once, and a piece still waiting is never reported scrapped (IsPendingPiece), as the server never knew it.
			DropPending(pending, "short of components");
			requests.Take(seq);
			if (const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(benchId)) {
				RecountBench(*bench);
			}
			++buildsTakenBack;
			REX::INFO("WorkshopSync: our {:08X} at workbench {:08X} taken back: the shared pile could not pay for it, request {} is closed unasked", a_piece, benchId, seq);
			return BuildTakeBack::kDone;
		}

		// Leaving the session: our pieces still waiting for an answer go (nothing we built at the host's settlements stays in
		// our game), and the host's unfinished pieces for friends go too.
		void ResetShared()
		{
			PutAwayShowAll("leaving the session");
			WorkshopCleared::Leave();
			SettlersShowAll("leaving the session");
			putAwayNoted = false;
			// The link failed (leaving for good goes on to LeaveShared). What we asked may have been lost on the way, or the
			// answer to it: a scrap, a store, a move or a repair stays open until the session's building is here again
			// (ResendEdits), and a build or a wire that was sent stays open, its piece standing, and is asked again after the welcome
			// (ResendAfterFailure); the host's game answers again what it made already. A build taken as refused whose piece is
			// still ours as we kept it is asked again too: the host may have made it after all, or our report of it been lost.
			// The pieces kept as ours stay ours (keptOwnPieces: not put away after the welcome).
			const auto loss = requests.LinkLost([](std::uint32_t a_piece) { return KeptStateOf(a_piece) != SharedWorkshop::KeptNow::kGone; });
			for (const auto& build : loss.dropBuilds) {
				DropPending(build, "leaving");  // never sent (kept back for its components): it goes, as before
			}
			if (loss.kept + loss.reasked > 0) {
				REX::INFO("WorkshopSync: the link went: {} requests kept open and {} builds taken as refused asked again after the welcome ({} settlers' jobs forgotten, {} pieces never asked gone)",
					loss.kept, loss.reasked, loss.forgotten, loss.dropBuilds.size());
			}
			for (const auto& later : adoptLater) {
				if (!later.first.dropped) {
					DropPending(later.first, "leaving");  // answered: the host's piece comes as a copy after the welcome
				}
			}
			adoptLater.clear();
			ForgetWaitingWords();
			heldBuilds.clear();  // (each went with loss.dropBuilds: its request was open until asked)
			wiresToCount.clear();
			taught.Clear();
			{
				std::scoped_lock l{ copyIdsLock };
				notOwnedBenches.clear();
			}
			madeHere.Clear();
			hiddenCopies.Clear();
			for (auto& item : making) {
				if (const auto ref = item.ref.get()) {
					Bury(*ref);
				}
			}
			making.clear();
			unopenedTold.clear();
			// The dev hold (wsmode hold) ends with the session: a run aborted while holding must not leave this game taking
			// every friend's request in the next session and letting it time out as refused.
			if (answersHeld) {
				REX::INFO("WorkshopSync: leaving the session: the held answers (wsmode hold) are served again");
				answersHeld = false;
			}
			answersLost = false;  // (wsmode lose, the same)
			hostGone = false;
			hostId.store(0);
			admitsCopies.store(false);
			friendsGame.store(false);
			mayBuild.store(true);
			// (SharedMove) Nothing is followed or kept any more: the copies go with the session.
			ClearGrab();
			heldBack.clear();
			movesWaiting.clear();
			SettlersForget(true);
			ForgetAsked();
		}

		// We left the session for good (after ResetShared): nothing is asked again. Our pieces still waiting for the host's answer
		// go (nothing we built at the host's settlements stays in our game); one kept as ours stays, as ours.
		void LeaveShared()
		{
			for (const auto& build : requests.Builds()) {
				DropPending(build, "leaving");
			}
			requests.Clear();
			keptOwnPieces.clear();
			robotsBefore.Left();
			{
				std::scoped_lock l{ settlersAwayLock };
				settlersAway.Left();
			}
			ForgetWaiting();  // (they stay in our world, as ours: the server names them again should we come back)
			resendDue = false;
			served.Clear();
			waitedRefusals.Clear();
			waitedBuilt.Clear();
		}

		// A save was loaded, or the world is gone: what waited was the old world's.
		void ForgetShared()
		{
			PutAwayShowAll("the world is gone");
			WorkshopCleared::ForgetWorld();
			SettlersForgetWorld();
			putAwayNoted = false;
			keptOwnPieces.clear();
			ForgetWaitingWords();
			waitingOwn.Loaded();
			requests.Clear();
			resendDue = false;
			served.Clear();  // (the host's side: the pieces it named are the old world's)
			waitedRefusals.Clear();
			waitedBuilt.Clear();
			adoptLater.clear();
			heldBuilds.clear();
			placedUnbound.clear();
			wiresToCount.clear();  // the old world's wires: never counted in the loaded world's budget
			// The host's side: each friend whose request was still being made waits for its answer. Told now that the
			// settlement isn't here (the world it was asked of is gone), rather than left to ANSWER_WAIT and its "no answer":
			// a build stays the friend's own, anything else stands as it was, as for any refusal.
			for (const auto& made : making) {
				if (made.request.op == Protocol::WorkshopRequestOp::kRepair) {
					AnswerRepair(made.request, Protocol::WorkshopAnswer::Why::kBenchNotLoaded);
				} else {
					Answer(made.request, Protocol::WorkshopAnswer::Why::kBenchNotLoaded, 0);
				}
			}
			making.clear();
			madeHere.Clear();
			hiddenCopies.Clear();
			ClearGrab();
			heldBack.clear();
			movesWaiting.clear();
			SettlersForget(false);
			ForgetAsked();
		}

		// A save is about to be written (kPreSaveGame, the main thread): nothing half-made may go into it. The host's pieces
		// made for friends and not finished yet are finished now if their 3D is there, else deleted and refused; a friend's
		// pieces still waiting for the host's answer go (nothing a friend built at the host's settlement stays in their save;
		// an answer "applied" after this finds ours gone and lets the host's copy come on its own, a refusal finds nothing to
		// keep). Both windows are short (a 3D is there within a frame or two, an answer within a round trip), so this is
		// rarely more than nothing.
		void SharedBeforeSave()
		{
			std::erase_if(making, [&](Making& a_making) {
				const auto& request = a_making.request;
				if (request.op == Protocol::WorkshopRequestOp::kScrap) {
					// Nothing half done to finish: the piece stands as it did. The engine's scrap (a Papyrus event, a deferred delete,
					// havok) is not run inside the pre-save hook; the friend presses again.
					REX::INFO("WorkshopSync: save: player {}'s request {} (scrap of {:08X}) refused as busy rather than scrapped inside the save", request.playerId, request.seq, request.target);
					Answer(request, Protocol::WorkshopAnswer::Why::kHostBusy, 0);
					return true;
				}
				if (request.op == Protocol::WorkshopRequestOp::kStore || request.op == Protocol::WorkshopRequestOp::kMove) {
					// Not the engine's store (a Papyrus event, a deferred delete, havok) inside the save hook: a pending store has no
					// half state, so it is refused and the friend presses again. A pending move likewise (a Papyrus event, havok):
					// the friend's copy goes back and they move it again.
					Answer(request, Protocol::WorkshopAnswer::Why::kHostBusy, 0);
					return true;
				}
				if (request.op == Protocol::WorkshopRequestOp::kRepair) {
					// Nor the engine's repair (the workbench's things changed, a model loaded again): nothing was taken yet, so
					// it is refused and the friend presses again.
					AnswerRepair(request, Protocol::WorkshopAnswer::Why::kHostBusy);
					return true;
				}
				const auto  ref = a_making.ref.get();
				const auto  bench = SaveGuard::LookUp<RE::TESObjectREFR>(request.workshop);
				if (request.op == Protocol::WorkshopRequestOp::kBuild && ref && bench && ref->Get3D()) {
					const auto steps = FinishPiece(*ref, *bench, true);
					REX::INFO("WorkshopSync: save: {:08X} built for player {} finished before it: {}", ref->GetFormID(), request.playerId, steps);
					Answer(request, Protocol::WorkshopAnswer::Why::kApplied, ref->GetFormID());
					return true;
				}
				if (ref) {
					Bury(*ref);
				}
				Answer(request, Protocol::WorkshopAnswer::Why::kFailed, 0);
				return true;
			});
			// The builds kept back are asked now: after the save nothing here would know them, and the host's copy comes.
			ReleaseHeld(Clock::now(), true, "a save");
			// Marked dropped, not taken out: the host may have built them already, and its answer must still be matched (the
			// host's copy then comes on its own). They no longer count as waiting (wsmode pending=; dropped= until answered).
			for (const auto& build : requests.DropBuilds()) {
				DropPending(build, "save");
			}
			std::erase_if(adoptLater, [&](const auto& a_later) { return Adopt(a_later.first, a_later.second); });
			for (const auto& later : adoptLater) {
				if (!later.first.dropped) {
					DropPending(later.first, "save");  // still held: gone rather than saved half ours
				}
			}
			adoptLater.clear();
		}
	}

	BuildTakeBack TakeBackBuild(std::uint32_t a_piece)
	{
		return TakeBackHeld(a_piece);
	}

	void BuildSettled(std::uint32_t a_piece)
	{
		MainThread::Assert("WorkshopSync::BuildSettled");
		SettleHeld(a_piece);
	}

	// ---- The host's settlement figures (WorkshopNumbers.h) ------------------------------------------------
	namespace
	{
		// The workshop bar's fill (1.11.240: +B33110; called from the workshop menu's events, not every frame): it asks
		// thirteen of the engine's Workshop getters about the open workbench, each a direct call (workbench in rcx, an int
		// back). On a friend's game each answers with the host's figure while the host's game tells that settlement's.
		constexpr REL::ID BAR_FILL{ 2225013 };
		// The engine's list of every workshop (BSTArray<ObjectRefHandle>): what Workshop::QAllWorkshopsArray (2194992, a
		// lea of this and a ret) hands the Pip-Boy's workshop page.
		constexpr REL::ID ALL_WORKSHOPS{ 4797403 };
		constexpr std::uint32_t MAX_WORKSHOPS = 2048;  // more than that is no list of workshops: not read

		struct BarSite
		{
			WorkshopNumbers::Bar what;
			std::size_t          offset;  // of the call in BAR_FILL
			REL::ID              target;  // Workshop::Get...
			const char*          figure;  // for the log
		};
		// In WorkshopNumbers::Bar's order (BarHook<Index> answers BAR_SITES[Index].what).
		constexpr std::array<BarSite, WorkshopNumbers::BARS> BAR_SITES{ {
			{ WorkshopNumbers::Bar::kPower, 0xCA, REL::ID(2194882), "the power made" },
			{ WorkshopNumbers::Bar::kFood, 0xD8, REL::ID(2194883), "the food" },
			{ WorkshopNumbers::Bar::kWater, 0xE6, REL::ID(2194884), "the water" },
			{ WorkshopNumbers::Bar::kBeds, 0xF4, REL::ID(2194885), "the beds" },
			{ WorkshopNumbers::Bar::kDefense, 0x100, REL::ID(2194886), "the defense" },
			{ WorkshopNumbers::Bar::kPopulation, 0x10B, REL::ID(2194887), "the people" },
			{ WorkshopNumbers::Bar::kHappiness, 0x116, REL::ID(2194888), "the happiness" },
			{ WorkshopNumbers::Bar::kFoodRating, 0x122, REL::ID(2194893), "the food's rating" },
			{ WorkshopNumbers::Bar::kWaterRating, 0x12D, REL::ID(2194894), "the water's rating" },
			{ WorkshopNumbers::Bar::kDefenseRating, 0x13B, REL::ID(2194895), "the defense's rating" },
			{ WorkshopNumbers::Bar::kBedsRating, 0x147, REL::ID(2194896), "the beds' rating" },
			{ WorkshopNumbers::Bar::kHappinessChange, 0x153, REL::ID(2194890), "the happiness arrow" },
			{ WorkshopNumbers::Bar::kPowerRating, 0x6BC, REL::ID(2194892), "the power's rating" },
		} };
		constexpr bool BarSitesInOrder()
		{
			for (std::size_t i = 0; i < BAR_SITES.size(); ++i) {
				if (static_cast<std::size_t>(BAR_SITES[i].what) != i) {
					return false;
				}
			}
			return true;
		}
		static_assert(BarSitesInOrder());

		// The getters take the workbench alone; the rest is passed on as it came, whatever a later game makes of it.
		using BarGetter = int (*)(RE::TESObjectREFR*, void*, void*, void*);
		std::array<BarGetter, WorkshopNumbers::BARS> barOriginals{};  // set before the calls are patched, never after
		bool                                         barInstalled = false;
		std::atomic<bool>                            barShown{ true };   // dev: off, the bar asks the engine as before
		std::atomic<std::uint32_t>                   barAnswers{ 0 };    // getter calls of the bar answered with the host's figure

		// On whatever thread fills the bar: only the locked figures. Nothing is written anywhere: the bar alone reads this.
		template <std::size_t Index>
		int BarHook(RE::TESObjectREFR* a_bench, void* a_2, void* a_3, void* a_4)
		{
			if (a_bench && barShown.load()) {
				std::optional<int> shown;
				{
					std::scoped_lock n{ numbersLock };
					shown = numbersHeard.OnBar(a_bench->GetFormID(), BAR_SITES[Index].what);
				}
				if (shown) {
					++barAnswers;
					return *shown;
				}
			}
			const auto original = barOriginals[Index];
			return original ? original(a_bench, a_2, a_3, a_4) : 0;
		}

		template <std::size_t Index>
		void* BarHookAt()
		{
			const BarGetter hook = &BarHook<Index>;
			return reinterpret_cast<void*>(hook);
		}

		template <std::size_t... Index>
		std::array<void*, sizeof...(Index)> BarHooks(std::index_sequence<Index...>)
		{
			return { BarHookAt<Index>()... };
		}

		WorkshopNumbers::Reporter  numbersReporter;         // the host's game: what the session was told
		WorkshopNumbers::Announcer numbersAnnouncer;        // a friend's game: the line said on entering workshop mode
		bool                       numbersServed = false;   // the host's game told figures this session
		bool                       numbersListWarned = false;
		std::size_t                numbersLogged = 0;       // settlements told when the log last said how many
		std::uint32_t              numbersTaken = 0;        // messages of the host's figures that changed what we hold
		std::uint32_t              numbersSaid = 0;         // lines said
		std::uint32_t              numbersUnsent = 0;       // messages that found the queue full (told again)

		// The host's game: the figures of every settlement our player owns, as our workshop bar would show them there.
		std::vector<WorkshopNumbers::Figures> OwnedFigures()
		{
			std::vector<WorkshopNumbers::Figures>                          out;
			static REL::Relocation<RE::BSTArray<RE::ObjectRefHandle>*> all{ ALL_WORKSHOPS };
			const auto*                                                    list = all.get();
			if (!list || list->size() > MAX_WORKSHOPS) {
				if (!std::exchange(numbersListWarned, true)) {
					REX::WARN("WorkshopSync: the game's list of workshops isn't where 1.11.240 has it ({} entries); friends see their own games' settlement figures", list ? list->size() : 0);
				}
				return out;
			}
			for (const auto& handle : *list) {
				const auto bench = handle.get();
				// A workbench of a plugin only we load, or made in play, names nothing on a friend's game.
				if (bench && !bench->IsDeleted() && Protocol::IsShareableRef(bench->GetFormID()) && HostsBench(bench.get())) {
					auto figures = WorkshopNumbers::Of(bench->GetFormID(), WorkshopResources::ReadFigures(*bench));
					SettlementGoals::JobsAt(figures.bench).PutOn(figures);
					out.push_back(figures);
				}
			}
			return out;
		}

		void NumbersFrame(Clock::time_point a_now, bool a_host)
		{
			if (a_host) {
				if (!Serves()) {
					// The rule went off in the session: the friends' games go back to their own figures.
					if (std::exchange(numbersServed, false)) {
						if (HostRules::InSession()) {
							PushShared(Protocol::Encode(Protocol::BenchNumbers{}));
						}
						numbersReporter.Forget();
					}
					return;
				}
				if (!numbersReporter.Due(a_now)) {
					return;
				}
				numbersServed = true;
				const auto owned = OwnedFigures();
				bool       full = false;
				for (const auto& word : numbersReporter.Update(owned)) {
					if (!full) {
						std::scoped_lock l{ outLock };
						full = !outgoing.Push({ Protocol::Encode(word), 0 });
					}
					if (full) {
						numbersReporter.Unsent(word);  // and those after it: never out of order
						++numbersUnsent;
					}
				}
				if (const auto told = numbersReporter.Benches(); told != numbersLogged) {
					numbersLogged = told;
					REX::INFO("WorkshopSync: the session is told the figures of {} settlements of ours ({} messages so far)", told, numbersReporter.Reports());
				}
				return;
			}
			std::optional<WorkshopNumbers::Figures> say;
			const auto                              open = OpenMenus::Open(OpenMenus::Menu::kWorkshop) ? OpenBench() : 0;
			{
				std::scoped_lock n{ numbersLock };
				say = numbersAnnouncer.Update(open != 0, open, numbersHeard);
			}
			if (say) {
				++numbersSaid;
				Hud::Notify(Text::Format("workshop.shared.figures", { { "people", say->population }, { "food", say->food }, { "water", say->water }, { "power", say->power },
																		 { "used", say->powerUsed }, { "safety", say->defense }, { "beds", say->beds }, { "happiness", say->happiness } }));
				REX::INFO("WorkshopSync: workshop mode at the host's settlement {:08X}: its figures said (people {}, food {}, water {}, power {} of which {} in use, defense {}, beds {}, happiness {}); the bar shows {}",
					say->bench, say->population, say->food, say->water, say->power, say->powerUsed, say->defense, say->beds, say->happiness,
					barInstalled && barShown.load() ? "them" : "our own world's");
			}
		}
	}

	void InstallNumbers()
	{
		if (barInstalled) {
			return;
		}
		// Every call as 1.11.240 has it, or none is patched: a bar with some figures the host's and some ours would lie.
		// Each call may hold the game's function or another plugin's hook of it, and ours then goes in front of it and calls it.
		const auto                                     fill = BAR_FILL.address();
		std::array<HookChain::Found, BAR_SITES.size()> found{};
		std::array<std::uintptr_t, BAR_SITES.size()>   at{};
		for (std::size_t i = 0; i < BAR_SITES.size(); ++i) {
			const auto& site = BAR_SITES[i];
			at[i] = HookChain::Site(BAR_FILL.id(), site.offset, site.target.address());
			found[i] = HookChain::AtCall(at[i], site.target.address());
			if (!found[i].Chains()) {
				REX::WARN("WorkshopSync: the workshop bar doesn't ask for {} ({:X}+{:X}) where 1.11.240 does (another plugin's patch?); the bar is not patched: at the host's settlement it shows this game's own figures, and the host's are said in a line",
					site.figure, fill, site.offset);
				return;
			}
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < BAR_SITES.size() * CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the workshop bar's hooks ({} bytes free); at the host's settlement the bar shows this game's own figures, and the host's are said in a line",
				trampoline.free_size());
			return;
		}
		// Each call's own target is known (just checked): set before the patch, so a hook never finds none.
		for (std::size_t i = 0; i < BAR_SITES.size(); ++i) {
			HookChain::Note(found[i], std::format("WorkshopSync: the workshop bar's {}", BAR_SITES[i].figure));
			barOriginals[i] = reinterpret_cast<BarGetter>(found[i].target);
		}
		const auto hooks = BarHooks(std::make_index_sequence<WorkshopNumbers::BARS>{});
		for (std::size_t i = 0; i < BAR_SITES.size(); ++i) {
			trampoline.write_call<5>(at[i], hooks[i]);
		}
		barInstalled = true;
		REX::INFO("WorkshopSync: workshop bar hooked ({:X}, {} calls): at a settlement the host owns, a friend's bar shows the host's figures", fill, BAR_SITES.size());
	}

	void OnBenchNumbers(const Protocol::BenchNumbers& a_numbers)
	{
		if (hosting) {
			return;  // our own game's figures are the session's
		}
		std::size_t held = 0;
		bool        changed = false;
		{
			std::scoped_lock n{ numbersLock };
			changed = numbersHeard.Take(a_numbers);
			held = numbersHeard.Benches();
		}
		if (changed) {
			++numbersTaken;
			REX::INFO("WorkshopSync: the host's settlement figures: {} told, {} settlements held", a_numbers.benches.size(), held);
		}
	}

	std::optional<Protocol::BenchFigures> HostFigures(std::uint32_t a_bench)
	{
		std::scoped_lock n{ numbersLock };
		return numbersHeard.Of(a_bench);
	}

	std::array<float, Protocol::RESOURCE_KINDS> FriendsWorth(std::uint32_t a_bench)
	{
		const auto it = friendsWorth.find(a_bench);
		return it != friendsWorth.end() ? it->second : ResourceMirror::Values{};
	}

	void SetBarForDev(bool a_on)
	{
		barShown.store(a_on);
	}

	std::string DescribeNumbers(RE::TESObjectREFR* a_bench)
	{
		std::size_t heard = 0;
		std::size_t leftOut = 0;
		{
			std::scoped_lock n{ numbersLock };
			heard = numbersHeard.Benches();
			leftOut = numbersLeftOut;
		}
		auto out = std::format("numbers: role={} serves={} hooks={} bar={} answers={} heard={} taken={} said={} benches={} reports={} unsent={} mirrorLeftOut={}",
			hosting ? "host" : "friend", Serves(), barInstalled ? BAR_SITES.size() : std::size_t{ 0 }, barShown.load() ? "on" : "off", barAnswers.load(), heard, numbersTaken,
			numbersSaid, numbersReporter.Benches(), numbersReporter.Reports(), numbersUnsent, leftOut);
		RE::NiPointer<RE::TESObjectREFR> open;
		auto*                            bench = a_bench;
		if (!bench) {
			static REL::Relocation<RE::ObjectRefHandle*> current{ CURRENT_WORKSHOP };
			open = current->get();
			bench = open.get();
		}
		if (!bench) {
			return out + " bench=none";
		}
		// The figures this game shows or tells there (a friend's game: the host's, as heard; the host's game: its own, if the
		// settlement is its player's), then what this world's own workbench counts (the engine's getters, never the bar's hooks).
		const auto                              id = bench->GetFormID();
		const auto                              own = WorkshopNumbers::Of(id, WorkshopResources::ReadFigures(*bench));
		const bool                              owned = OwnBench(bench);
		std::optional<WorkshopNumbers::Figures> shown;
		if (!hosting) {
			shown = HostFigures(id);
		} else if (owned && Serves()) {
			shown = own;
		}
		out += std::format(" bench={:08X} owned={} hosts={} mirrorOn={}", id, owned ? 1 : 0, shown ? 1 : 0, onBenches.On().contains(id) ? 1 : 0);
		if (shown) {
			out += std::format(" power={} powerUsed={} food={} water={} defense={} beds={} population={} happiness={} target={} flags={:02X}", shown->power, shown->powerUsed,
				shown->food, shown->water, shown->defense, shown->beds, shown->population, shown->happiness, shown->happinessTarget, shown->flags);
		}
		if (hosting) {
			out += std::format(" told={}", shown && numbersReporter.Told(id) == shown ? 1 : 0);
		}
		out += std::format(" ownPower={} ownPowerUsed={} ownFood={} ownWater={} ownDefense={} ownBeds={} ownPopulation={} ownHappiness={}", own.power, own.powerUsed, own.food,
			own.water, own.defense, own.beds, own.population, own.happiness);
		return out;
	}

	void InstallPicks()
	{
		if (picksInstalled) {
			return;
		}
		struct Site
		{
			REL::ID       function;
			std::size_t   offset;
			REL::ID       target;
			void*         hook;
			void**        original;  // where the call's own target goes (the first site of each hook)
			const char*   what;
		};
		const auto at = [](auto& a_original) { return reinterpret_cast<void**>(&a_original); };
		const std::array<Site, 11> sites{ {
			{ PICK_GENERAL, PICK_BLOCKED_CALL, IS_INTERACTION_BLOCKED, reinterpret_cast<void*>(&PickBlockedHook), at(originalIsBlocked), "the general pick's test" },
			{ PICK_WIRE, PICK_BLOCKED_CALL, IS_INTERACTION_BLOCKED, reinterpret_cast<void*>(&PickBlockedHook), at(originalIsBlocked), "the wire pick's test" },
			{ CAN_STORE_PLACEMENT_ITEM, CAN_STORE_CALL, CAN_STORE_REF, reinterpret_cast<void*>(&CanStoreHook), at(originalCanStore), "the store test" },
			{ REQUEST_STORE_PLACEMENT_ITEM, REQUEST_STORE_CALL, CAN_STORE_REF, reinterpret_cast<void*>(&CanStoreHook), at(originalCanStore), "the store request's test" },
			{ CAN_SCRAP_PLACEMENT_REF, CAN_SCRAP_CALL, CAN_SCRAP_REF, reinterpret_cast<void*>(&CanScrapHook), at(originalCanScrap), "the scrap button" },
			{ REQUEST_SCRAP_PLACEMENT_ITEM, REQUEST_SCRAP_CALL, CAN_SCRAP_REF, reinterpret_cast<void*>(&ScrapKeyHook), at(originalCanScrap), "the scrap key" },
			{ CAN_SELECT_PLACEMENT_REF, CAN_SELECT_CALL, WORKSHOP_CAN_SELECT_REF, reinterpret_cast<void*>(&CanSelectHook), at(originalCanSelect), "the move button" },
			{ WORKSHOP_MENU_EVENT, MENU_SELECT_CALL, WORKSHOP_CAN_SELECT_REF, reinterpret_cast<void*>(&SelectKeyHook), at(originalCanSelect), "the menu's Accept (the grab)" },
			{ WORKSHOP_MENU_EVENT, MENU_STORE_CALL, CAN_STORE_PLACEMENT_ITEM, reinterpret_cast<void*>(&StoreKeyHook), at(originalCanStoreItem), "the menu's Store key" },
			{ SCRAP_ACCEPT, SCRAP_ACCEPT_CALL, SCRAP_REFERENCE, reinterpret_cast<void*>(&ScrapAcceptHook), at(originalScrapReference), "the scrap confirmation's Yes" },
			{ STORE_ACCEPT, STORE_ACCEPT_CALL, DESTROY_ITEM, reinterpret_cast<void*>(&StoreAcceptHook), at(originalDestroyItem), "the store box's Yes" },
		} };
		// Every site as 1.11.240 has it (a call to the function the plugin expects), or none is patched: the hooks only make
		// sense together (a copy picked but not refused at the gates could be scrapped for free).
		// A site may hold another plugin's hook of the call instead (ours then goes in front of it and calls it). Sites that
		// keep one original between them must reach the same function, or that original would be wrong for one of them.
		std::array<HookChain::Found, 11> found{};
		for (std::size_t i = 0; i < sites.size(); ++i) {
			const auto& site = sites[i];
			found[i] = HookChain::AtCall(HookChain::Site(site.function.id(), site.offset, site.target.address()), site.target.address());
			bool shared = true;
			for (std::size_t j = 0; j < i; ++j) {
				shared = shared && (sites[j].original != site.original || found[j].function == found[i].function);
			}
			if (!found[i].Chains() || !shared) {
				REX::WARN("WorkshopSync: {} ({:X}+{:X}) doesn't call what 1.11.240 calls there (another plugin's patch?); the shared workshop's picks are not patched, so the host's pieces can't be wired by friends",
					site.what, site.function.address(), site.offset);
				return;
			}
		}
		// The picks' own calls: each pick's run (the pick watch's ray) and its cast's sorted hits (the watch's view of the whole
		// cast), each hit's reference in both picks (a friend's stand-in named the player: passed by), the general filter, which
		// admits the copies the test above admitted, and the wire filter (watched: its verdicts and the wire's target). Each
		// patched only if 1.11.240's call is there: without them the picks still work, unwatched, a stand-in in front hides what
		// is behind it, and a copy the general filter refuses stays unpicked.
		const std::array<Site, 8> watch{ {
			{ FOREGROUND_JOB, FOREGROUND_PICK_CALL, PICK_GENERAL, reinterpret_cast<void*>(&GeneralPickHook), at(originalGeneralPick), "the general pick's run" },
			{ PICK_GENERAL, PICK_SORT_CALL, PICK_SORT, reinterpret_cast<void*>(&PickSortHook), at(originalPickSort), "the general pick's cast" },
			{ PICK_GENERAL, PICK_HIT_CALL, FIND_BODY_REF, reinterpret_cast<void*>(&PickHitHook), at(originalFindBodyRef), "the general pick's hits" },
			{ PICK_WIRE, PICK_HIT_CALL, FIND_BODY_REF, reinterpret_cast<void*>(&PickHitHook), at(originalFindBodyRef), "the wire pick's hits" },
			{ PICK_GENERAL, PICK_FILTER_CALL, GENERAL_FILTER, reinterpret_cast<void*>(&PickFilterHook), at(originalGeneralFilter), "the general pick's filter" },
			{ FOREGROUND_JOB, FOREGROUND_WIRE_CALL, PICK_WIRE, reinterpret_cast<void*>(&WirePickHook), at(originalWirePick), "the wire pick's run" },
			{ PICK_WIRE, PICK_SORT_CALL, PICK_SORT, reinterpret_cast<void*>(&PickSortHook), at(originalPickSort), "the wire pick's cast" },
			{ PICK_WIRE, PICK_FILTER_CALL, WIRE_FILTER, reinterpret_cast<void*>(&WireFilterHook), at(originalWireFilter), "the wire filter" },
		} };
		// Each the game's call or another plugin's hook of it. The sites that keep one original between them (both casts, both
		// hits) go in only where they reach the same function (HookChain::Pick, the game's where either still calls it).
		std::array<HookChain::Found, 8> watchFound{};
		for (std::size_t i = 0; i < watch.size(); ++i) {
			watchFound[i] = HookChain::AtCall(HookChain::Site(watch[i].function.id(), watch[i].offset, watch[i].target.address()), watch[i].target.address());
		}
		std::array<bool, 8> watchable{};
		for (std::size_t i = 0; i < watch.size(); ++i) {
			const auto&                   site = watch[i];
			std::vector<HookChain::Found> group;
			for (std::size_t j = 0; j < watch.size(); ++j) {
				if (watch[j].original == site.original) {
					group.push_back(watchFound[j]);
				}
			}
			watchable[i] = HookChain::Joins(watchFound[i], HookChain::Pick(group, site.target.address()));
			if (!watchable[i]) {
				REX::WARN("WorkshopSync: {} ({:X}+{:X}) doesn't call what 1.11.240 calls there (another plugin's patch?); not watched", site.what, site.function.address(), site.offset);
			}
		}
		// One call stub per distinct hook: nine, and the watch's six (both picks' casts share one, and both picks' hits).
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < 15 * CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the shared workshop's hooks ({} bytes free); the host's pieces can't be wired by friends", trampoline.free_size());
			return;
		}
		for (std::size_t i = 0; i < sites.size(); ++i) {
			const auto& site = sites[i];
			HookChain::Note(found[i], std::format("WorkshopSync: {}", site.what));
			const auto original = trampoline.write_call<5>(HookChain::Site(site.function.id(), site.offset, site.target.address()), site.hook);
			if (!*site.original) {
				*site.original = reinterpret_cast<void*>(original);
			}
		}
		std::size_t watched = 0;
		for (std::size_t i = 0; i < watch.size(); ++i) {
			if (watchable[i]) {
				HookChain::Note(watchFound[i], std::format("WorkshopSync: {}", watch[i].what));
				const auto original = trampoline.write_call<5>(HookChain::Site(watch[i].function.id(), watch[i].offset, watch[i].target.address()), watch[i].hook);
				if (!*watch[i].original) {
					*watch[i].original = reinterpret_cast<void*>(original);
				}
				++watched;
			}
		}
		picksInstalled = true;
		REX::INFO("WorkshopSync: workshop mode's picks hooked ({} sites, and {} of the picks' own calls): at a settlement the host owns, a friend can highlight and wire the host's pieces, never grab them, and their scrap or store of one is asked of the host",
			sites.size(), watched);
	}

	void OnRequest(const Protocol::WorkshopRequest& a_request)
	{
		if (!Serves()) {
			Answer(a_request, hosting ? Protocol::WorkshopAnswer::Why::kOff : Protocol::WorkshopAnswer::Why::kHostAway, 0);
			return;
		}
		if (Protocol::WorkshopRequestOp::IsEdit(a_request.op)) {
			// Asked again after the friend's link failed: one waiting its turn is answered once it ran, and one that ran is
			// answered as it went, never run again (its piece's ID may be another's by now).
			if (std::ranges::any_of(making, [&](const Making& a_making) { return a_making.request == a_request; })) {
				return;
			}
			if (const auto ran = served.AnswerFor(a_request)) {
				++answeredAgain;
				REX::INFO("WorkshopSync: player {}'s request {} ({}) asked again: it ran already, answered again", a_request.playerId, a_request.seq, Protocol::OpName(a_request.op));
				Answer(a_request, ran->why, ran->piece);
				return;
			}
		}
		if (a_request.op == Protocol::WorkshopRequestOp::kRepair || Protocol::WorkshopRequestOp::IsSettler(a_request.op)) {
			// Asked from the settlement itself, as a build is (SharedWorkshop::AskerNear; the rest is judged by the op's own facts).
			if (const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop); bench && IsWorkbenchAnchor(bench) && HostsBench(bench) && AskerAway(a_request, bench)) {
				if (a_request.op == Protocol::WorkshopRequestOp::kRepair) {
					Answer(a_request, Protocol::WorkshopAnswer::Why::kOutOfReach, 0);
				} else {
					AnswerSettler(a_request, Protocol::WorkshopAnswer::Why::kOutOfReach);
				}
				return;
			}
		}
		if (a_request.op == Protocol::WorkshopRequestOp::kRepair) {
			TakeRepair(a_request);  // its own facts and refusals (WorkshopDamage.h)
			return;
		}
		if (Protocol::WorkshopRequestOp::IsSettler(a_request.op)) {
			ServeSettler(a_request);  // a job for one of our settlers: its own facts and refusals (SettlerRequests.h)
			return;
		}
		if (a_request.op == Protocol::WorkshopRequestOp::kBuild || a_request.op == Protocol::WorkshopRequestOp::kWire) {
			// Asked again: the friend's link failed before our answer reached it (or before its request reached us), or it is
			// asked once more after our game reloaded or started again (SharedWorkshop::AskedAgain says what is answered).
			SharedWorkshop::AgainFacts again;
			again.beingMade = std::ranges::any_of(making, [&](const Making& a_making) { return a_making.request == a_request; });
			again.served = again.beingMade ? std::nullopt : served.MadeFor(a_request);
			if (again.served) {
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(*again.served);
				again.servedStands = ref && !ref->IsDeleted() && !ref->IsDisabled();
				// A runtime id goes to another reference once ours is deleted: ours is the request's base, at its workbench, at its
				// spot. One that isn't (another piece under the id now, or ours moved since by our player) is answered as gone: the
				// friend's piece goes, and our piece, if it still stands elsewhere, comes to them as a copy.
				const auto bench = again.servedStands ? BenchOf(*ref) : nullptr;
				const auto at = again.servedStands ? ref->data.location : RE::NiPoint3{};
				const float dx = at.x - a_request.position[0], dy = at.y - a_request.position[1], dz = at.z - a_request.position[2];
				again.servedFits = again.servedStands && (a_request.op == Protocol::WorkshopRequestOp::kWire ||
				                                             (BaseIdOf(*ref) == a_request.base && !IsCopy(ref) && bench && bench->GetFormID() == a_request.workshop &&
				                                                 dx * dx + dy * dy + dz * dz <= ADOPT_RADIUS * ADOPT_RADIUS));
			} else if (!again.beingMade && a_request.op == Protocol::WorkshopRequestOp::kBuild) {
				again.atSpot = OurPieceAtSpot(a_request);
			}
			const auto verdict = SharedWorkshop::AskedAgain(a_request.op, again);
			switch (verdict.what) {
			case SharedWorkshop::Again::kWait:
				REX::INFO("WorkshopSync: player {}'s request {} ({}) asked again while it is being made: answered once it is", a_request.playerId, a_request.seq,
					Protocol::OpName(a_request.op));
				return;
			case SharedWorkshop::Again::kMadeThen:
				if (again.served) {
					++answeredAgain;
					REX::INFO("WorkshopSync: player {}'s request {} ({}) asked again: made already as {:08X}, answered again", a_request.playerId, a_request.seq,
						Protocol::OpName(a_request.op), verdict.piece);
				} else {
					++answeredAtSpot;
					REX::INFO("WorkshopSync: player {}'s request {} (build) at workbench {:08X}: our {:08X} of its base stands at its spot already (made before a reload or a restart, its answer lost): answered with it",
						a_request.playerId, a_request.seq, a_request.workshop, verdict.piece);
				}
				Answer(a_request, Protocol::WorkshopAnswer::Why::kApplied, verdict.piece);
				return;
			case SharedWorkshop::Again::kGone:
				++answeredAgain;
				REX::INFO("WorkshopSync: player {}'s request {} ({}) asked again: made already as {:08X}, gone since (scrapped or stored{}): answered so", a_request.playerId,
					a_request.seq, Protocol::OpName(a_request.op), *again.served, again.servedStands ? ", its id another piece's now" : "");
				Answer(a_request, Protocol::WorkshopAnswer::Why::kNoSuchPiece, 0);
				return;
			case SharedWorkshop::Again::kNew:
				break;
			}
		}
		const auto facts = FactsOf(a_request);
		// (A move has checks of its own besides: SharedMove::Refusal; a refused one says the facts it was refused on.)
		const bool moving = a_request.op == Protocol::WorkshopRequestOp::kMove;
		const auto move = moving ? MoveFactsOf(a_request, facts.targetAtBench) : SharedMove::MoveFacts{};
		const bool waits = moving && SharedMove::Waits(facts, move, {});
		if (waits) {
			REX::INFO("WorkshopSync: the move of our {:08X} for player {}'s request {} waits: what we hold in workshop mode is wired to it", a_request.target, a_request.playerId, a_request.seq);
		}
		if (const auto why = waits ? std::nullopt : moving ? SharedMove::Refusal(facts, move) : SharedWorkshop::Refusal(a_request.op, facts)) {
			const bool said = waitedRefusals.Said(a_request, *why);  // (it waited, and is refused as the last time)
			if (moving && !said) {
				LogMoveRefused(a_request, move);
			}
			if (*why == Protocol::WorkshopAnswer::Why::kBenchUnopened && unopenedTold.insert(a_request.workshop).second) {
				// The engine makes a workbench's workshop data (its grids, its stored items) when its workshop is first opened,
				// and saves it with the bench; a settlement the host took by console (or never built at) has none. Made by
				// us it would be a struct of the engine's we never saw made: the host opens the workshop once instead.
				Hud::Notify(Text::Get("workshop.shared.host_open_bench"));
			}
			Answer(a_request, *why, 0);
			if (!said) {
				SayWireRefused(a_request, *why);
			}
			return;
		}
		if (making.size() >= SharedWorkshop::MAX_PENDING) {
			Answer(a_request, Protocol::WorkshopAnswer::Why::kHostBusy, 0);
			return;
		}
		if (a_request.op == Protocol::WorkshopRequestOp::kWire || Protocol::WorkshopRequestOp::IsEdit(a_request.op)) {
			making.push_back({ a_request, {}, Clock::now() });  // made (or scrapped, or stored) at the next frame, out of the request's handler
			return;
		}
		// The piece, where the friend's workshop mode put theirs; finished once its 3D is there (MakeRequests).
		Protocol::WorkshopItem item;
		item.workshop = a_request.workshop;
		item.base = a_request.base;
		std::copy(a_request.position.begin(), a_request.position.end(), item.position);
		std::copy(a_request.rotation.begin(), a_request.rotation.end(), item.rotation);
		item.scale = a_request.scale;
		const auto made = Create(item, Scripts::kAtFinish);  // its scripts started by its finish (MakeRequests), once
		if (!made || !made->ref.get()) {
			Answer(a_request, Protocol::WorkshopAnswer::Why::kFailed, 0);
			return;
		}
		// The workshop builds a container empty. One whose base holds things of its own is made full by Create, and would be
		// loot on the host's own piece (the friend's adopted copy of it is empty: it is the friend's own build), as the copies
		// of such a base are emptied the moment they are made (World::Empty).
		if (const auto base = RE::TESForm::GetFormByID<RE::TESBoundObject>(a_request.base); ComesStocked(base)) {
			EmptyNow(*made->ref.get());  // there and then: the friend's first put may follow at once
			REX::INFO("WorkshopSync: {:08X} (base {:08X}) built for player {} comes with things in it: emptied as the workshop builds it", made->ref.get()->GetFormID(), a_request.base,
				a_request.playerId);
		}
		making.push_back({ a_request, made->ref, Clock::now() });
	}

	void Unsent(std::span<const std::uint8_t> a_packet, std::uint32_t a_lacked)
	{
		if (Protocol::PeekType(a_packet) != Protocol::MessageType::kReportWorkshopRequest) {
			return;
		}
		if (const auto request = Protocol::DecodeWorkshopRequest(a_packet)) {
			OnAnswer(SharedWorkshop::UnsentAnswer(*request, a_lacked));
		}
	}

	void OnAnswer(const Protocol::WorkshopAnswer& a_answer)
	{
		const auto pending = requests.Take(a_answer.seq);
		if (pending && a_answer.why == Protocol::WorkshopAnswer::Why::kWaits) {
			WaitsForHost(a_answer.seq, *pending);
			return;
		}
		if (!pending) {
			if (const auto waits = waitingOwn.FindNumber(a_answer.seq)) {
				WaitingAnswered(a_answer, WaitingOwn::Piece{ *waits });
				return;
			}
			if (const auto ref = waitingOwn.RefOf(a_answer.seq)) {
				// A save was loaded since: the server has named what waits in it, and the piece isn't loaded here yet.
				if (const auto word = waitingWords.find(*ref); word != waitingWords.end()) {
					if (!WaitingOwn::Answer(word->second.piece, a_answer.why, a_answer.refId)) {
						waitingWords.erase(word);
					} else if (a_answer.playerId != 0) {
						word->second.host = a_answer.playerId;
					}
					return;
				}
			}
			if (waitingEdits.contains(a_answer.seq)) {
				WaitingEditAnswered(a_answer);
				return;
			}
			// A build taken as refused (no answer in ANSWER_WAIT) and kept as ours: the host's game was slow, not gone. Made, it
			// is the host's piece after all, and ours its copy, our report of it withdrawn (Adopt); refused, it stays ours.
			auto late = requests.TakeLate(a_answer.seq);
			if (late && a_answer.why == Protocol::WorkshopAnswer::Why::kWaits) {
				WaitsForHost(a_answer.seq, *late);
				return;
			}
			if (late && a_answer.why == Protocol::WorkshopAnswer::Why::kApplied) {
				const Key hosts{ a_answer.playerId, a_answer.refId };
				switch (SharedWorkshop::OnHostsMade(KeptStateOf(late->piece))) {
				case SharedWorkshop::HostsMade::kAdopt:
					late->reported = true;
					++answersLateAdopted;
					REX::INFO("WorkshopSync: request {} at workbench {:08X}, taken as refused, answered late: made as the host's {:08X}", a_answer.seq, late->bench, a_answer.refId);
					Answered(a_answer.seq, late->op, a_answer.why, *late, hosts);
					return;
				case SharedWorkshop::HostsMade::kWithdraw:
					REX::INFO("WorkshopSync: request {} at workbench {:08X}, taken as refused, answered late: made as the host's {:08X}, ours changed since", a_answer.seq,
						late->bench, a_answer.refId);
					WithdrawHosts(*late, hosts, "answered late");
					return;
				case SharedWorkshop::HostsMade::kNothing:
					REX::INFO("WorkshopSync: request {} at workbench {:08X}, taken as refused, answered late: made as the host's {:08X}; our {:08X} is gone since (scrapped or stored): the host's stands alone",
						a_answer.seq, late->bench, a_answer.refId, late->piece);
					return;
				}
				return;
			}
			++answersUnknown;
			return;
		}
		if (a_answer.why == Protocol::WorkshopAnswer::Why::kOff) {
			// The rule is off at the server: nothing more is asked this session, so no build waits a round trip for the same
			// answer. (A "no host's game" is not held against the session: the server also says it in the moments the host's
			// game isn't welcomed, and the welcome's host id already keeps a dedicated server from being asked at all.)
			if (!std::exchange(hostGone, true)) {
				REX::INFO("WorkshopSync: the server answered '{}': nothing more is asked of the host this session", Protocol::Name(a_answer.why));
			}
		}
		Answered(a_answer.seq, pending->op, a_answer.why, *pending, Key{ a_answer.playerId, a_answer.refId });
	}

	void OnWaitingPieces(const Protocol::WaitingPieces& a_word)
	{
		MainThread::Assert("WorkshopSync::OnWaitingPieces");
		for (const auto& piece : a_word.pieces) {
			waitingWords.insert_or_assign(piece.refId, WaitingWord{ piece, a_word.hostId });
		}
		REX::INFO("WorkshopSync: the server names {} pieces of ours that waited for the host; {} to look at", a_word.pieces.size(), waitingWords.size());
	}

	// ---- The shared workshop's settlers (SettlerRequests.h) ----------------------------------------------
	//
	// At a settlement the host owns, the settlers are the host's game's: their jobs are in its save. A friend's job for one
	// (workshop mode's command: the settler selected, then a crop, a bed or a post) is kept from the friend's game's
	// workshop scripts and asked of the host's game, which gives the settler the job with the workshop's own script.
	namespace
	{
		// PlayerCharacter's give-command (+D733A0 in 1.11.240): the player in command mode (workshop mode's settler selection
		// too) gives the commanded actor a command. At +0x153 it sends the scripts' event (OnCommandModeGiveCommand) through
		// TESObjectREFR_Events::SendCommandModeGiveCommand (+52C310); what it does after is the actor's own (its command type
		// set, its package picked again) and no workshop work: the assignment is all in the event's scripts
		// (WorkshopNPCScript, WorkshopObjectScript.ActivatedByWorkshopActor, WorkshopParentScript.AssignActorToObjectPUBLIC).
		// Read from the disassembly, not run.
		constexpr REL::ID     GIVE_COMMAND{ 2233152 };
		constexpr std::size_t GIVE_COMMAND_EVENT_CALL = 0x153;
		constexpr REL::ID     SEND_GIVE_COMMAND{ 2201591 };
		// Actor::SetCommandState(bool enable, bool workshop) (+C745D0): what the scripts' SetDoingFavor reaches. It does nothing
		// for an actor without an AI process, and ending the mode clears the player's commanded actor only while that is this one.
		constexpr REL::ID       SET_COMMAND_STATE{ 2229916 };
		constexpr std::uint32_t WORK_OBJECT_KEYWORD = 0x00020592;  // WorkshopWorkObject: what a settler works at (WorkshopObjectScript.RequiresActor)
		constexpr std::uint32_t COMPANION_FACTION = 0x00023C01;    // CurrentCompanionFaction: the scripts' own command refuses the player's companion

		using GiveCommandFn = void (*)(RE::NiPointer<RE::TESObjectREFR>&, RE::NiPointer<RE::TESObjectREFR>&, std::uint32_t);
		GiveCommandFn originalGiveCommand = nullptr;
		std::uint32_t assignsAsked = 0;      // ours: jobs asked of the host's game (nothing assigned here)
		std::uint32_t assignsNotAsked = 0;   // ...kept from our scripts and not asked either (a notice said why)
		std::uint32_t assignsApplied = 0;    // ...the host's game gave the settler the job
		std::uint32_t assignsRefused = 0;    // ...refused, or never answered
		std::uint32_t assignsServed = 0;     // the host's side: friends' jobs given to our settlers
		std::uint32_t assignsTurnedDown = 0; // ...refused
		std::uint32_t assignsPaced = 0;      // ...of those, refused for coming too fast (SettlerRequests::Pace)
		SettlerRequests::Pace servePace;     // friends' settler requests served, per player (the main thread)

		// ---- Supply lines and moves for the host's settlers (SettlerTransfers.h) ----
		//
		// 1.11.240, read from the disassembly, not run. Workshop mode's menu (2224973) offers Supply Line on the selected actor
		// when it carries the caravan keyword (the data at 4798240) and our player has Local Leader (Actor::GetPerkRank 2230125,
		// called at +0x2E54 with the perk at 4798248), and Move when it carries the move keyword (4798242) and is alive (its
		// slot 0xC0, IsDead); each opens the caravan menu with its action keyword (4798244 for a supply line, 4798246 for a
		// move). The caravan menu (Workshop_CaravanMenu::Call 2225103) lists the settlements of the engine's list of workshops
		// (Workshop::QAllWorkshopsArray 2194992) its filter (2225111, called at +0x2F9) keeps: those whose workbench reads a
		// workshopPlayerOwned value other than 0 (through its ActorValueOwner: TESObjectREFR's vtable 1493042, slot 1,
		// TESObjectREFR::GetActorValue 2201003), not the settler's own, for a supply line not linked to it yet
		// (BGSLocation::AreLocationsLinked 2199663 with the caravan link keyword 4797310), and whose workbench carries the
		// workshop keyword 4799854 exactly when the open workbench does (workshop mode opens the menu with that keyword as the
		// list's "one of" when the open workbench has it, else its "none of"; the population and 2225114 tests are off). The pick
		// calls TESObjectREFR_Events::SendWNPCTransferEvent (2201647, at +0xE7: the settler's smart pointer, the location, the
		// action keyword), which the settler's WorkshopNPCScript turns into the supply line or the move.
		constexpr REL::ID        CARAVAN_KEYWORD{ 4798240 };        // what Supply Line is offered on (WorkshopAllowCaravan)
		constexpr REL::ID        MOVE_KEYWORD{ 4798242 };           // what Move is offered on (WorkshopAllowMove)
		constexpr REL::ID        SUPPLY_ACTION_KEYWORD{ 4798244 };  // the caravan menu's action for a supply line
		constexpr REL::ID        MOVE_ACTION_KEYWORD{ 4798246 };    // ...for a move
		constexpr REL::ID        LOCAL_LEADER_PERK{ 4798248 };
		constexpr REL::ID        WORKSHOP_MENU{ 2224973 };
		constexpr std::size_t    WORKSHOP_MENU_PERK_CALL = 0x2E54;
		constexpr REL::ID        GET_PERK_RANK{ 2230125 };
		constexpr REL::ID        CARAVAN_MENU_CALL{ 2225103 };
		constexpr std::size_t    CARAVAN_FILTER_CALL = 0x2F9;
		constexpr REL::ID        CARAVAN_FILTER{ 2225111 };
		constexpr std::size_t    CARAVAN_TRANSFER_CALL = 0xE7;
		constexpr REL::ID        SEND_TRANSFER_EVENT{ 2201647 };
		constexpr REL::ID        REF_VALUE_VTABLE{ 1493042 };  // RE::VTABLE::TESObjectREFR[7]: its ActorValueOwner vtable
		constexpr std::size_t    GET_VALUE_SLOT = 1;
		constexpr REL::ID        REF_GET_VALUE{ 2201003 };     // what the slot holds in 1.11.240
		constexpr std::uintptr_t VALUE_OWNER_OFFSET = 0x58;   // TESObjectREFR's ActorValueOwner (CommonLibF4's layout too)
		constexpr std::size_t    CARAVAN_FILTER_OWNER_LEA = 0x50;  // the filter's lea rcx,[rdi+58h]: the workbench's ActorValueOwner
		constexpr REL::ID        ARE_LOCATIONS_LINKED{ 2199663 };  // BGSLocation::AreLocationsLinked(BGSLocation&, BGSLocation&, BGSKeyword&)
		constexpr REL::ID        CARAVAN_LINK_KEYWORD{ 4797310 };  // the location link a supply line makes (the filter's)
		constexpr REL::ID        CARAVAN_MATCH_KEYWORD{ 4799854 }; // the workbench keyword the menu matches between the two ends
		constexpr REL::ID        ALL_WORKSHOPS_ARRAY{ 2194992 };  // Workshop::QAllWorkshopsArray (the list itself is ALL_WORKSHOPS, 4797403)
		constexpr REL::ID        SETTLEMENT_KEYWORD{ 4797293 };          // a workbench's settlement location's keyword (the filter's)
		constexpr REL::ID        FIND_LOCATION_WITH_KEYWORD{ 2199627 };  // BGSLocation::FindLocationWithKeyword
		constexpr auto           SETTLEMENTS_EVERY = std::chrono::seconds(5);

		using PerkRankFn = std::uint8_t (*)(RE::Actor*, RE::BGSPerk*);
		using CaravanFilterFn = std::int32_t (*)(void*, const void*);
		using TransferEventFn = void (*)(const RE::NiPointer<RE::TESObjectREFR>*, RE::BGSLocation*, RE::BGSKeyword*);
		using GetValueFn = float (*)(const RE::ActorValueOwner*, const RE::ActorValueInfo&);
		PerkRankFn      originalPerkRank = nullptr;
		CaravanFilterFn originalCaravanFilter = nullptr;
		TransferEventFn originalTransferEvent = nullptr;  // set once all four are hooked
		GetValueFn      originalRefGetValue = nullptr;
		thread_local bool inCaravanList = false;  // the caravan menu's filter runs on this thread now
		// The open caravan menu's list was made from the host's settlements (the filter ran while the host's game ran the open
		// settlement): its pick is never our game's own, even if the host's game has gone by then. Cleared by the pick and when
		// workshop mode closes.
		std::atomic<bool> listedFromHost{ false };

		std::uint32_t transfersAsked = 0;       // ours: supply lines and moves asked of the host's game (none sent here)
		std::uint32_t transfersNotAsked = 0;    // ...kept from our game and not asked either (a notice said why)
		std::uint32_t transfersApplied = 0;     // ...the host's game sent the settler
		std::uint32_t transfersRefused = 0;     // ...refused, or never answered
		std::uint32_t transfersServed = 0;      // the host's side: friends' supply lines and moves sent
		std::uint32_t transfersTurnedDown = 0;  // ...refused
		std::uint32_t theirsKept = 0;           // our settlement menus' picks for another player's NPC, kept from our scripts

		SettlerTransfers::Teller   settlementsSent;   // the host's game: what it told of its settlements
		Clock::time_point          nextSettlementsRound{};
		SettlerTransfers::Heard    hostSettlements;   // a friend's game: what the host's game said (the main thread)
		// What the hooks read, on whatever thread the engine asks: the host's settlements (ascending), its Local Leader rank
		// (-1: not said), and the workbench workshop mode is open at while the host's game runs that settlement (0: none).
		std::mutex                 hostOwnedLock;
		std::vector<std::uint32_t> hostOwned;
		std::atomic<int>           hostRank{ -1 };
		std::atomic<std::uint32_t> hostRunsOpen{ 0 };
		std::atomic<std::uint32_t> listedAnswers{ 0 };  // the list's owned values answered for the host (the dev line)
		std::atomic<std::uint32_t> perkAnswers{ 0 };    // the menu's Local Leader asks answered with the host's rank

		// Whether one of the host's pieces stands at the workbench as our copy, read at most twice a second (NpcSync asks every
		// frame of workshop mode).
		struct HostsCopyThere
		{
			std::uint32_t     bench = 0;
			Clock::time_point at{};
			bool              there = false;
		};
		HostsCopyThere hostsCopyThere;

		bool HostsCopyAt(std::uint32_t a_bench)
		{
			const auto now = Clock::now();
			if (hostsCopyThere.bench != a_bench || now - hostsCopyThere.at > std::chrono::milliseconds(500)) {
				std::scoped_lock l{ copyIdsLock };
				const auto       host = hostId.load();
				hostsCopyThere = { a_bench, now,
					std::ranges::any_of(copyBuilders, [&](const auto& a_copy) { return a_copy.second == host && copyBenches.Of(a_copy.first) == a_bench; }) };
			}
			return hostsCopyThere.there;
		}

		// ---- The host's settlers named to friends (SettlerRoster.h) ----
		//
		// Workshop mode offers Command on an actor that carries the workshop's command keyword (WorkshopAllowCommand, a
		// default object; the scripts add it to a settler in each save): the general pick's filter asks IsWorkshopNPC (+4FDCE0)
		// and the menu's Command asks the keyword itself (2224973+0x3463, then SetCommandState). Both ask through the actor's
		// IKeywordFormBase::HasKeyword, Actor's slot 1 of that vtable (+4FDD50, a thunk to the reference: rcx - 0x50). On a
		// friend's game that slot answers yes for the command keyword on the host's settlers the host's game named at the
		// settlement workshop mode is open at, a settlement the host's game runs; for anything else, and everywhere else,
		// what the engine says. Read from the disassembly of 1.11.240, not run.
		constexpr REL::ID       ACTOR_KEYWORD_VTABLE{ 48089 };  // RE::VTABLE::Actor[6]: Actor's IKeywordFormBase vtable
		constexpr std::size_t   HAS_KEYWORD_SLOT = 1;
		constexpr REL::ID       REF_HAS_KEYWORD{ 2200857 };       // what the slot holds in 1.11.240 (TESObjectREFR's thunk)
		constexpr std::size_t   REF_HAS_KEYWORD_ADJUST = 0x11;    // ...its `add rcx, -0x50` (from the base to the reference)
		constexpr std::uintptr_t KEYWORD_BASE_OFFSET = 0x50;      // TESObjectREFR's IKeywordFormBase (CommonLibF4's layout too)
		constexpr REL::ID       COMMAND_KEYWORD{ 4798238 };       // the default object's keyword (what IsWorkshopNPC asks first)
		constexpr auto          ROSTER_EVERY = std::chrono::seconds(2);
		constexpr auto          OFFER_EVERY = std::chrono::milliseconds(250);

		using HasKeywordFn = bool (*)(const RE::IKeywordFormBase*, const RE::BGSKeyword*, const RE::TBO_InstanceData*);
		HasKeywordFn                       originalActorHasKeyword = nullptr;
		SettlerRoster::Book                roster;      // a friend's game: the host's settlers, as the server told them (main thread)
		SettlerRoster::Reporter            rosterSent;  // the host's game: what it told of its settlements (main thread)
		Clock::time_point                  nextRosterRound{};
		std::size_t                        settlementsCutWarned = 0;  // the owned count last warned as over MAX_HOST_SETTLEMENTS
		std::unordered_set<std::uint32_t>  settlersCutWarned;         // workbenches warned as over MAX_BENCH_SETTLERS (once each)
		Clock::time_point                  nextOffer{};
		std::vector<std::uint32_t>         offeredHere;  // the main thread's copy of `offered`
		// What the slot's hook reads, on whatever thread the engine asks: the keyword (null while nothing is offered) and the
		// offered actors' form ids, ascending.
		std::atomic<const RE::BGSKeyword*> offeredKeyword{ nullptr };
		std::mutex                         offeredLock;
		std::vector<std::uint32_t>         offered;
		std::atomic<std::uint32_t>         offeredYes{ 0 };  // the hook's answers changed to yes (the dev line)
		std::uint32_t                      rosterTaken = 0;  // lists heard from the server

		// Whether the host's game is known to run the settlement of this workbench, for the settlement's own pieces
		// (WorldPieceOf): the rule hands pieces over, no answer said the workbench isn't the host's, and something says it is
		// (an applied answer for it, the host's game naming it among its settlements or naming its settlers there, one of the
		// host's pieces standing there as our copy). Without that nothing is assumed, as for the settlers
		// (SettlerRequests::HostRuns): the piece is scrapped or stored the engine's way, as before the rule. The main thread.
		bool HostRunsBench(std::uint32_t a_bench)
		{
			MainThread::Assert("WorkshopSync::HostRunsBench");
			return a_bench != 0 &&
			       SettlerRequests::HostRuns(HandsOver(), taught.IsNotOwned(a_bench), taught.IsOwned(a_bench), hostSettlements.Owns(a_bench) || HostsCopyAt(a_bench) || roster.Any(a_bench), RunnerOf(a_bench) != 0);
		}

		// What the give-command's and the caravan pick's hooks read, on whatever thread the engine runs them (workshop mode's
		// Accept: the UI's thread): the main thread's view, set every frame of a session (SettlerRequests::HookView). What a
		// hook keeps from the engine there is decided on the main thread (PostGive, PostPick).
		std::mutex                         hookViewLock;
		SettlerRequests::HookView          hookView;
		std::atomic<std::uint32_t>         settlerPosted{ 0 };   // commands and picks kept from the engine off the main thread, decided there
		std::atomic<std::uint32_t>         settlerDropped{ 0 };  // ...dropped when that ran: a load came between, or a reference changed
		std::uint32_t                      settlerLate = 0;      // ...where the main thread found the game's own path after all: the engine's event sent then

		const RE::BGSKeyword* CommandKeyword()
		{
			static REL::Relocation<const RE::BGSKeyword**> keyword{ COMMAND_KEYWORD };
			return *keyword;
		}

		const RE::BGSKeyword* CaravanKeyword()
		{
			static REL::Relocation<const RE::BGSKeyword**> keyword{ CARAVAN_KEYWORD };
			return *keyword;
		}

		const RE::BGSKeyword* MoveKeyword()
		{
			static REL::Relocation<const RE::BGSKeyword**> keyword{ MOVE_KEYWORD };
			return *keyword;
		}

		bool ActorHasKeywordHook(const RE::IKeywordFormBase* a_this, const RE::BGSKeyword* a_keyword, const RE::TBO_InstanceData* a_data)
		{
			const bool engine = originalActorHasKeyword(a_this, a_keyword, a_data);
			const auto keyword = offeredKeyword.load(std::memory_order_acquire);
			// Command, and with the transfers' hooks in place Supply Line and Move (SettlerTransfers.h): the host's game judges
			// each, and refuses one its own workshop mode wouldn't offer.
			if (engine || keyword == nullptr || a_keyword == nullptr ||
				(a_keyword != keyword && (originalTransferEvent == nullptr || (a_keyword != CaravanKeyword() && a_keyword != MoveKeyword())))) {
				return engine;
			}
			const auto ref = reinterpret_cast<const RE::TESObjectREFR*>(reinterpret_cast<std::uintptr_t>(a_this) - KEYWORD_BASE_OFFSET);
			const auto id = ref->GetFormID();
			bool       yes = false;
			{
				std::scoped_lock l{ offeredLock };
				yes = std::ranges::binary_search(offered, id);
			}
			if (yes) {
				offeredYes.fetch_add(1, std::memory_order_relaxed);
			}
			return SettlerRoster::Answer(engine, true, yes);
		}

		void Offer(std::vector<std::uint32_t> a_ids)
		{
			std::ranges::sort(a_ids);
			if (a_ids == offeredHere) {
				return;
			}
			if (offeredHere.empty() != a_ids.empty()) {
				REX::INFO("WorkshopSync: workshop mode at {:08X} offers Command on {} of the host's settlers its game named there", OpenBench(), a_ids.size());
			}
			offeredHere = a_ids;
			if (a_ids.empty()) {
				offeredKeyword.store(nullptr, std::memory_order_release);  // the hook stops reading the list before it empties
			}
			{
				std::scoped_lock l{ offeredLock };
				offered = std::move(a_ids);
			}
			if (!offeredHere.empty()) {
				offeredKeyword.store(CommandKeyword(), std::memory_order_release);
			}
		}

		// A friend's game: the host's settlers it named at the settlement workshop mode is open at, as our game's NPCs, while
		// that settlement is one the host's game runs (SettlerRoster::Offers).
		void OfferFrame(Clock::time_point a_now)
		{
			const auto bench = OpenBench();
			if (bench == 0) {
				hostRunsOpen.store(0, std::memory_order_release);
				listedFromHost.store(false, std::memory_order_release);  // no caravan menu without workshop mode
				Offer({});  // at once: workshop mode closed
				return;
			}
			if (a_now < nextOffer) {
				return;
			}
			nextOffer = a_now + OFFER_EVERY;
			const bool runs = HostRunsSettlement(bench);
			hostRunsOpen.store(runs ? bench : 0, std::memory_order_release);  // the caravan menu's list and Local Leader (SettlerTransfers.h)
			const auto open = originalActorHasKeyword ? bench : 0;
			if (open == 0) {
				Offer({});
				return;
			}
			std::vector<std::uint32_t> ids;
			if (SettlerRoster::Offers(HandsOver(), originalGiveCommand != nullptr, open, runs)) {
				for (const auto settler : roster.Of(open)) {
					if (const auto local = NpcSync::LocalRef(settler); local != 0) {
						ids.push_back(local);
					}
				}
			}
			Offer(std::move(ids));
		}

		// The host's own game: the settlers of each settlement our player owns, those loaded, as the session knows them. A
		// settler is what our own workshop mode offers Command on (the engine's keyword, as IsWorkshopNPC asks it first),
		// alive and enabled, linked to the workbench as one of its workshop's, and not our player's companion (the host's
		// game gives a companion no job: SettlerRequests::Refusal).
		std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> OurSettlers()
		{
			std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> out;
			const auto lists = RE::ProcessLists::GetSingleton();
			const auto keyword = CommandKeyword();
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!lists || !keyword) {
				return out;
			}
			const auto companions = RE::TESForm::GetFormByID<RE::TESFaction>(COMPANION_FACTION);
			for (const auto& handle : lists->highActorHandles) {
				const auto actor = handle.get();
				if (!actor || actor.get() == player || actor->IsDead(false) || actor->IsDeleted() || actor->IsDisabled() || Puppets::IsPuppet(actor.get())) {
					continue;
				}
				if (!static_cast<const RE::IKeywordFormBase&>(*actor).HasKeyword(keyword) || (companions && actor->IsInFaction(companions))) {
					continue;
				}
				const auto bench = BenchOf(*actor);
				if (!bench || !IsWorkbenchAnchor(bench) || !HostsBench(bench) || !Protocol::IsShareableRef(bench->GetFormID())) {
					continue;
				}
				if (const auto session = NpcSync::SessionId(actor->GetFormID()); session != 0) {
					out[bench->GetFormID()].push_back(session);
				}
			}
			return out;
		}

		// A workbench's settlement location, as the engine finds a workshop's (its current location's ancestor with the
		// settlement keyword: the caravan menu's filter asks the same).
		RE::BGSLocation* SettlementOf(const RE::TESObjectREFR* a_ref)
		{
			static REL::Relocation<RE::BGSKeyword**>                                        keyword{ SETTLEMENT_KEYWORD };
			static REL::Relocation<RE::BGSLocation* (*)(RE::BGSLocation*, RE::BGSKeyword*)> find{ FIND_LOCATION_WITH_KEYWORD };
			const auto location = a_ref ? a_ref->GetCurrentLocation() : nullptr;
			return location && *keyword ? find(location, *keyword) : nullptr;
		}

		// Every settlement's workbench in our game (the engine's list of workshops: persistent references, loaded or not).
		std::vector<RE::NiPointer<RE::TESObjectREFR>> AllBenches()
		{
			using AllFn = RE::BSTArray<RE::ObjectRefHandle>& (*)();
			static REL::Relocation<AllFn>                  all{ ALL_WORKSHOPS_ARRAY };
			std::vector<RE::NiPointer<RE::TESObjectREFR>> out;
			for (const auto& handle : all()) {
				if (auto ref = handle.get(); ref && IsWorkbenchAnchor(ref.get())) {
					out.push_back(std::move(ref));
				}
			}
			return out;
		}

		// ---- The host's pieces that have a settler (TakenPieces.h) ----
		//
		// The workshop card (+B309E0, ID 2225003) warns of a piece that wants a settler and has none. It asks for the piece's
		// owner, an actor, with +27FE30 (ID 2190215: the reference's extra data) at +0x1040, and only looks whether there is
		// one. That one call is answered for the host's pieces; nothing else the game asks of an owner is, and no copy is
		// given one.
		constexpr REL::ID        CARD{ 2225003 };
		constexpr std::ptrdiff_t CARD_OWNER_CALL = 0x1040;
		constexpr REL::ID        ACTOR_OWNER{ 2190215 };

		using ActorOwnerFn = RE::Actor* (*)(const RE::ExtraDataList*);
		ActorOwnerFn                             originalActorOwner = nullptr;
		TakenPieces::Book                        hostsTaken;  // a friend's game: as the server told them (main thread)
		TakenPieces::Reporter                    takenSent;  // the host's game (main thread)
		Clock::time_point                        nextTakenRound{};
		Clock::time_point                        nextTakenLook{};
		std::mutex                               takenLock;
		std::vector<const RE::ExtraDataList*>    takenHere;  // those of the open settlement, ascending: only ever compared (takenLock)
		std::atomic<std::uint32_t>               takenYes{ 0 };

		// On the thread that draws the card: no lookup of a form.
		RE::Actor* CardOwnerHook(const RE::ExtraDataList* a_extra)
		{
			const auto owner = originalActorOwner(a_extra);
			if (owner || !a_extra) {
				return owner;
			}
			{
				std::scoped_lock l{ takenLock };
				if (!std::ranges::binary_search(takenHere, a_extra, std::less<>{})) {
					return nullptr;
				}
			}
			++takenYes;
			return RE::PlayerCharacter::GetSingleton();  // the card only asks whether there is one
		}

		void ShowTaken(std::vector<const RE::ExtraDataList*> a_here)
		{
			std::ranges::sort(a_here, std::less<>{});
			std::scoped_lock l{ takenLock };
			takenHere = std::move(a_here);
		}

		// The host's game: the pieces with a living settler, of each settlement of our player's that is loaded.
		std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> OurTakenPieces()
		{
			static REL::Relocation<ActorOwnerFn>                          ownerOf{ ACTOR_OWNER };
			std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> out;
			for (const auto& bench : AllBenches()) {
				if (!bench || !bench->Get3D() || !HostsBench(bench.get()) || !Protocol::IsShareableRef(bench->GetFormID())) {
					continue;
				}
				auto&      pieces = out[bench->GetFormID()];
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				for (const auto& child : children->linkedChildren) {
					const auto piece = child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD ? child.REFR.get() : nullptr;
					if (!piece || !piece->extraList || piece->IsDeleted() || piece->IsDisabled() || IsCopy(piece.get())) {
						continue;
					}
					const auto id = piece->GetFormID();
					const auto owner = Protocol::IsRuntimeRef(id) || Protocol::IsShareableRef(id) ? ownerOf(piece->extraList.get()) : nullptr;
					if (owner && !owner->IsDead(false) && !owner->IsDeleted() && !owner->IsDisabled()) {
						pieces.push_back(id);
					}
				}
			}
			return out;
		}

		// A friend's game, in workshop mode at a settlement the host's game runs: our copies of the taken pieces it built, and
		// the settlement's own that are taken.
		void LookTaken()
		{
			const auto                            open = OpenBench();
			std::vector<const RE::ExtraDataList*> here;
			if (open != 0 && HostRunsSettlement(open)) {
				const auto host = hostId.load();
				for (const auto piece : hostsTaken.Of(open)) {
					RE::NiPointer<RE::TESObjectREFR> ref;
					if (Protocol::IsRuntimeRef(piece)) {
						const auto it = copies.find(WorkshopPower::Key{ host, piece });
						ref = it != copies.end() ? Live(it->second) : nullptr;
					} else {
						ref.reset(SaveGuard::LookUp<RE::TESObjectREFR>(piece));
					}
					if (ref && ref->extraList) {
						here.push_back(ref->extraList.get());
					}
				}
			}
			ShowTaken(std::move(here));
		}

		void TakenFrame(Clock::time_point a_now)
		{
			if (Serves()) {
				if (a_now >= nextTakenRound) {
					nextTakenRound = a_now + ROSTER_EVERY;
					for (const auto& list : takenSent.Round(OurTakenPieces())) {
						REX::INFO("WorkshopSync: our pieces with a settler at workbench {:08X} told to friends: {}", list.bench, list.pieces.size());
						PushShared(Protocol::Encode(list, Protocol::MessageType::kReportTakenPieces));
					}
				}
			} else {
				takenSent.Forget();  // the rule off, or out of the session: the server forgets ours as the host leaves
			}
			if (originalActorOwner && a_now >= nextTakenLook) {
				nextTakenLook = a_now + OFFER_EVERY;
				LookTaken();
			}
		}

		void TakenForget(bool a_leaving)
		{
			ShowTaken({});
			if (a_leaving) {
				hostsTaken.Clear();
			}
			if (takenSent.Forget() && !a_leaving && Serves()) {
				PushShared(Protocol::Encode(Protocol::TakenPieces{}, Protocol::MessageType::kReportTakenPieces));  // the old world's
			}
			nextTakenRound = {};
		}

		// ---- The host's settlers and their jobs (SettlerJobs.h) ----
		//
		// The workshop card (CARD) names a settler's job: +37D4F0 (ID 2194878), its only caller, at +0x988. It answers from the
		// actor's caravan value and the workbench's pieces it owns, 0 to 11 (Protocol::SettlerJob). And the talk of an NPC who can
		// be recruited asks whether they are in WorkshopNPCFaction, by the game's GetInFaction condition (+59DF90, ID 2203813),
		// which the recruiter's scripts alone put them in. Both are answered here in a friend's game, for the host's settlers;
		// nothing is given to the actors, which the friend's save would keep.
		constexpr std::ptrdiff_t CARD_JOB_CALL = 0x988;
		constexpr REL::ID        SETTLER_JOB{ 2194878 };
		constexpr REL::ID        IN_FACTION_CONDITION{ 2203813 };
		constexpr std::uint32_t  WORKSHOP_NPC_FACTION = 0x000337F3;
		constexpr auto           RECRUITS_EVERY = std::chrono::seconds(1);
		constexpr int            ALL_BENCHES_EVERY = 5;  // rounds: the settlements that aren't loaded are looked at this seldom

		using SettlerJobFn = std::uint8_t (*)(RE::Actor*);
		SettlerJobFn                                               originalSettlerJob = nullptr;
		RE::SCRIPT_FUNCTION::ConditionFunction_t*                  originalInFaction = nullptr;
		SettlerJobs::Book                                          hostsJobs;  // a friend's game: as the server told them (main thread)
		SettlerJobs::Reporter                                      jobsSent;   // the host's game (main thread)
		Clock::time_point                                          nextJobsRound{};
		Clock::time_point                                          nextJobsLook{};
		Clock::time_point                                          nextRecruitsLook{};
		bool                                                       jobsStale = false;  // told, then the rule went off: the server may still keep it
		int                                                        jobsRounds = 0;
		std::mutex                                                 jobsLock;       // the two below, which the hooks read on any thread
		std::vector<std::pair<const RE::Actor*, std::uint8_t>>     jobsHere;       // the open settlement's, ascending: only ever compared
		std::vector<std::uint32_t>                                 recruitedHere;  // our game's form ids, ascending
		std::atomic<const void*>                                   recruitFaction{ nullptr };  // WorkshopNPCFaction while there are any
		std::atomic<std::uint32_t>                                 jobsYes{ 0 };
		std::atomic<std::uint32_t>                                 recruitedYes{ 0 };

		// On the thread that draws the card: no lookup of a form.
		std::uint8_t CardJobHook(RE::Actor* a_settler)
		{
			const auto                  engine = originalSettlerJob(a_settler);
			std::optional<std::uint8_t> host;
			{
				std::scoped_lock l{ jobsLock };
				const auto       it = std::ranges::lower_bound(jobsHere, a_settler, std::less<>{}, &std::pair<const RE::Actor*, std::uint8_t>::first);
				if (it != jobsHere.end() && it->first == a_settler) {
					host = it->second;
				}
			}
			const auto job = SettlerJobs::CardJob(engine, host);
			if (job != engine) {
				++jobsYes;
			}
			return job;
		}

		bool InFactionHook(RE::ConditionCheckParams& a_params, void* a_first, void* a_second, float& a_result)
		{
			const bool handled = originalInFaction(a_params, a_first, a_second, a_result);
			const auto faction = recruitFaction.load(std::memory_order_acquire);
			if (faction && a_first == faction && a_result == 0.0f && a_params.actionRef) {
				const auto       id = a_params.actionRef->GetFormID();
				std::scoped_lock l{ jobsLock };
				if (std::ranges::binary_search(recruitedHere, id)) {
					a_result = 1.0f;
					++recruitedYes;
				}
			}
			return handled;
		}

		// The host's recruits, for the condition: the plugins' own NPCs, since the runtime ones' copies are in the faction by
		// the roll (NpcRoll::Shared). Not one of the companions' kind: a friend's own may be travelling with them. Looked up again
		// every RECRUITS_EVERY: most of them (Sheffield too) are no form of ours until their cell is loaded.
		void ShowRecruited()
		{
			std::vector<std::uint32_t> here;
			for (const auto settler : hostsJobs.Recruited()) {
				const auto local = NpcSync::LocalRef(settler);
				const auto actor = local != 0 ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
				if (actor && !Spawns::IsCompanionKind(actor)) {
					here.push_back(local);
				}
			}
			std::ranges::sort(here);
			const void* faction = here.empty() ? nullptr : RE::TESForm::GetFormByID<RE::TESFaction>(WORKSHOP_NPC_FACTION);
			{
				std::scoped_lock l{ jobsLock };
				recruitedHere = std::move(here);
			}
			recruitFaction.store(faction, std::memory_order_release);
		}

		// The host's game: the living settlers of each settlement of our player's, the ones that aren't loaded when a_all.
		std::unordered_map<std::uint32_t, SettlerJobs::List> OurJobs(bool a_all)
		{
			static REL::Relocation<SettlerJobFn>                 jobOf{ SETTLER_JOB };
			std::unordered_map<std::uint32_t, SettlerJobs::List> out;
			const auto                                           settlers = RE::TESForm::GetFormByID<RE::TESFaction>(WORKSHOP_NPC_FACTION);
			if (!settlers) {
				return out;
			}
			for (const auto& bench : AllBenches()) {
				const bool loaded = bench && bench->Get3D();
				if (!bench || !(loaded || a_all) || !Protocol::IsShareableRef(bench->GetFormID())) {
					continue;
				}
				auto& list = out[bench->GetFormID()];
				if (!HostsBench(bench.get())) {
					continue;  // none of ours: one told before, and lost since, is told empty
				}
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				for (const auto& child : children->linkedChildren) {
					const auto ref = child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD ? child.REFR.get() : nullptr;
					const auto actor = ref ? ref->As<RE::Actor>() : nullptr;  // (a turret is one too: not in the faction)
					if (!actor || actor->IsDeleted() || actor->IsDead(false) || Puppets::IsPuppet(actor) || !actor->IsInFaction(settlers)) {
						continue;
					}
					if (const auto session = NpcSync::SessionId(actor->GetFormID()); session != 0) {
						list.push_back({ session, loaded ? jobOf(actor) : Protocol::SettlerJob::JOB_UNKNOWN });
					}
				}
			}
			return out;
		}

		// A friend's game, in workshop mode at a settlement the host's game runs: the host's settlers there, as our actors.
		void LookJobs()
		{
			const auto                                             open = OpenBench();
			std::vector<std::pair<const RE::Actor*, std::uint8_t>> here;
			if (open != 0 && HostRunsSettlement(open)) {
				for (const auto& entry : hostsJobs.Of(open)) {
					const auto local = NpcSync::LocalRef(entry.settler);
					if (const auto actor = local != 0 ? SaveGuard::LookUp<RE::Actor>(local) : nullptr) {
						here.emplace_back(actor, entry.job);
					}
				}
			}
			std::ranges::sort(here, std::less<>{}, &std::pair<const RE::Actor*, std::uint8_t>::first);
			std::scoped_lock l{ jobsLock };
			jobsHere = std::move(here);
		}

		void JobsFrame(Clock::time_point a_now)
		{
			if (Serves()) {
				if (a_now >= nextJobsRound) {
					nextJobsRound = a_now + ROSTER_EVERY;
					if (std::exchange(jobsStale, false)) {
						PushShared(Protocol::Encode(Protocol::SettlerJobs{}, Protocol::MessageType::kReportSettlerJobs));
					}
					for (const auto& list : jobsSent.Round(OurJobs(jobsRounds++ % ALL_BENCHES_EVERY == 0))) {
						REX::INFO("WorkshopSync: our settlers and their jobs at workbench {:08X} told to friends: {}", list.bench, list.settlers.size());
						PushShared(Protocol::Encode(list, Protocol::MessageType::kReportSettlerJobs));
					}
				}
			} else {
				// The rule off, or out of the session. The server forgets ours as the host leaves, but not for the rule: once we
				// serve again it is told to, before the lists.
				jobsStale = jobsSent.Forget() || jobsStale;
				jobsRounds = 0;
			}
			if (originalSettlerJob && a_now >= nextJobsLook) {
				nextJobsLook = a_now + OFFER_EVERY;
				LookJobs();
			}
			if (originalInFaction && a_now >= nextRecruitsLook && hostsJobs.Benches() != 0) {
				nextRecruitsLook = a_now + RECRUITS_EVERY;
				ShowRecruited();
			}
		}

		void JobsForget(bool a_leaving)
		{
			{
				std::scoped_lock l{ jobsLock };
				jobsHere.clear();
			}
			if (a_leaving) {
				hostsJobs.Clear();
			}
			ShowRecruited();
			if (jobsSent.Forget() && !a_leaving && Serves()) {
				PushShared(Protocol::Encode(Protocol::SettlerJobs{}, Protocol::MessageType::kReportSettlerJobs));  // the old world's
			}
			nextJobsRound = {};
			jobsRounds = 0;
		}

		// The workbench of the settlement at that location, if any.
		RE::NiPointer<RE::TESObjectREFR> BenchAt(const RE::BGSLocation* a_location)
		{
			if (!a_location) {
				return {};
			}
			for (auto& bench : AllBenches()) {
				if (SettlementOf(bench.get()) == a_location) {
					return bench;
				}
			}
			return {};
		}

		std::uint8_t OurLocalLeader()
		{
			static REL::Relocation<RE::BGSPerk**> perk{ LOCAL_LEADER_PERK };
			const auto                           player = RE::PlayerCharacter::GetSingleton();
			return player && *perk ? player->GetPerkRank(*perk) : 0;
		}

		// The host's own game: every settlement our player owns, and our Local Leader rank, told on a change.
		void SettlementsRound(Clock::time_point a_now)
		{
			if (a_now < nextSettlementsRound) {
				return;
			}
			nextSettlementsRound = a_now + SETTLEMENTS_EVERY;
			std::vector<std::uint32_t> owned;
			for (const auto& bench : AllBenches()) {
				if (HostsBench(bench.get())) {
					owned.push_back(bench->GetFormID());
				}
			}
			if (owned.size() > Protocol::MAX_HOST_SETTLEMENTS && owned.size() != settlementsCutWarned) {
				settlementsCutWarned = owned.size();
				REX::WARN("WorkshopSync: we own {} settlements, {} over the limit of {} are not told to friends", owned.size(), owned.size() - Protocol::MAX_HOST_SETTLEMENTS, Protocol::MAX_HOST_SETTLEMENTS);
			}
			if (const auto told = settlementsSent.Round(std::move(owned), OurLocalLeader())) {
				REX::INFO("WorkshopSync: our settlements told to friends: {} (Local Leader {})", told->benches.size(), told->localLeader);
				PushShared(Protocol::Encode(*told, Protocol::MessageType::kReportHostSettlements));
			}
		}

		// Whether workshop mode is kept shut at the workbench for our player (SharedWorkshop::RefusesBench). Any thread.
		bool RefusesOpening(std::uint32_t a_bench)
		{
			SharedWorkshop::BenchDoor door;
			door.friendsGame = friendsGame.load();
			door.mayBuild = mayBuild.load();
			if (a_bench == 0 || !door.friendsGame || door.mayBuild) {
				return false;  // (the lock only where it can matter)
			}
			std::scoped_lock l{ hostOwnedLock };
			door.hostSaysOwned = std::ranges::binary_search(hostOwned, a_bench);
			return SharedWorkshop::RefusesBench(door);
		}

		// Workshop mode open at a settlement of the host's where our player may not build (the right taken away meanwhile, or
		// workshop mode opened before we were in the session): left, as the player leaves it, and said once. The main thread.
		constexpr auto    DOOR_EXIT_EVERY = std::chrono::seconds(2);  // asked again if the engine didn't leave it by then
		Clock::time_point nextDoorExit{};
		std::uint32_t     doorExitOf = 0;     // the workbench it was asked for (0: none)
		std::uint32_t     doorExits = 0;      // workshop mode left for the player

		void DoorFrame(Clock::time_point a_now)
		{
			const auto bench = OpenBench();
			if (bench == 0 || !OpenMenus::Open(OpenMenus::Menu::kWorkshop) || !RefusesOpening(bench)) {
				doorExitOf = 0;
				return;
			}
			if (doorExitOf == bench && a_now < nextDoorExit) {
				return;
			}
			nextDoorExit = a_now + DOOR_EXIT_EVERY;
			if (std::exchange(doorExitOf, bench) != bench) {
				++doorExits;
				REX::INFO("WorkshopSync: workshop mode at the host's workbench {:08X} is left: the host hasn't let our player build there", bench);
				Hud::Notify(Text::Get("workshop.shared.no_right"));
			}
			RE::Workshop::RequestExitWorkshop(false);
		}

		// ---- Whose game runs each settlement (SettlementRunners.h) ----
		//
		// Every game, the host's too, tells the settlements its player owns; the server answers with those a friend's game runs.
		// At one our game runs, what our player built before the session is told to the others (SharesBuiltAt). At one another
		// player runs, our own pieces are put away (PutAwayFrame), and the host's game says and serves nothing there though its
		// player may own it by now (HostsBench).

		SettlementRunners::Reporter ownSent;           // what the server was told that our player owns
		Clock::time_point           nextOwnRound{};
		std::mutex                  runnersLock;
		SettlementRunners::Table    runners;           // under runnersLock
		bool                        lookAgain = false;  // the attached cells are looked over again for what our player built

		std::uint32_t RunnerOf(std::uint32_t a_bench)
		{
			std::scoped_lock l{ runnersLock };
			return runners.Of(a_bench);
		}

		bool RunByAnother(std::uint32_t a_bench)
		{
			const auto runner = RunnerOf(a_bench);
			return runner != 0 && runner != ourId;
		}

		bool RunsAny()
		{
			std::scoped_lock l{ runnersLock };
			return runners.RunsAny(ourId);
		}

		std::size_t RunnersKnown()
		{
			std::scoped_lock l{ runnersLock };
			return runners.Size();
		}

		bool SharesBuiltAt(std::uint32_t a_bench)
		{
			return SettlementRunners::SharesOlder(RunnerOf(a_bench), ourId, BuiltWalk::Shares(hosting, HostRules::Get()) && !PutsAwayAt(a_bench));
		}

		bool HostsBench(RE::TESObjectREFR* a_bench)
		{
			return OwnBench(a_bench) && RunnerOf(a_bench->GetFormID()) == 0;
		}

		void OwnSettlementsRound(Clock::time_point a_now)
		{
			if (a_now < nextOwnRound || !RuleOn() || !HostRules::InSession()) {
				return;
			}
			nextOwnRound = a_now + SETTLEMENTS_EVERY;
			std::vector<Protocol::OwnSettlement> owned;
			for (const auto& bench : AllBenches()) {
				if (OwnBench(bench.get())) {
					const auto at = SpotOfRef(*bench);
					owned.push_back({ bench->GetFormID(), at.cell, at.worldspace, at.x, at.y, at.z });
				}
			}
			if (const auto told = ownSent.Round(std::move(owned))) {
				REX::INFO("WorkshopSync: the settlements our player owns, told to the server: {}", told->owned.size());
				PushShared(Protocol::Encode(*told));
			}
		}

		// What the hooks read: the host's settlements as heard.
		void PublishHostSettlements()
		{
			{
				std::scoped_lock l{ hostOwnedLock };
				hostOwned = hostSettlements.Owned();
			}
			const auto rank = hostSettlements.LocalLeader();
			hostRank.store(rank ? static_cast<int>(*rank) : -1, std::memory_order_release);
		}

		// ---- A friend's own pieces at the host's settlements, put away for the session (PutAway.h) ----
		//
		// In a friend's game under the shared workshop: each of the host's settlements (hostSettlements) that is loaded has its
		// list of workshop items read a few times a second; our own pieces from before the session in it (never a copy, never
		// one made or kept in the session, never an actor) are culled, and with bPutAwayWalkThrough their collision is switched
		// off too. Only those two things: a node's culled flag and a body's collision switch are not saved, so nothing is
		// disabled, moved, unlinked or deleted, and nothing needs undoing in a save. (Collision stays by default: a loose object
		// resting on a piece falls when it goes, and where it lands is saved, measured on the rig.) A 3D made anew (a cell loaded again) is told again; leaving the session,
		// a settlement the host loses and the switch turned off show them again.

		constexpr auto PUT_AWAY_EVERY = std::chrono::milliseconds(500);

		bool PutAwayActive()
		{
			return !hosting && PutAway::Active(Config::Get().putAwayOwnSettlements, HandsOver());
		}

		// The settlements whose pieces of ours are put away, ascending: the host's (a friend's game), and those another friend runs
		// (any game, the host's too).
		std::vector<std::uint32_t> PutAwayBenches()
		{
			std::vector<std::uint32_t> out;
			if (!Config::Get().putAwayOwnSettlements || !HostRules::InSession()) {
				return out;
			}
			{
				std::scoped_lock l{ runnersLock };
				out = runners.OfOthers(ourId);
			}
			if (PutAwayActive()) {
				for (const auto bench : hostSettlements.Owned()) {
					if (RunnerOf(bench) == 0) {
						out.push_back(bench);
					}
				}
				std::ranges::sort(out);
			}
			return out;
		}

		// Culled (again each time: a 3D that is loaded again comes back shown), and, when a_collision, its collision off.
		void PutAwayHide(RE::TESObjectREFR& a_ref, bool a_cull, bool a_collision)
		{
			if (const auto root = a_ref.Get3D()) {
				if (a_cull && !root->GetAppCulled()) {
					root->SetAppCulled(true);
				}
				if (a_collision) {
					RE::bhkWorld::EnableCollision(root, false, true, true);
				}
			}
		}

		// Shown, and solid again. a_root: the 3D we switched the collision of off; a 3D made since has its own collision.
		void PutAwayShow(RE::TESObjectREFR& a_ref, std::uintptr_t a_root, bool a_force = false)
		{
			if (const auto root = a_ref.Get3D()) {
				if (root->GetAppCulled()) {
					root->SetAppCulled(false);
				}
				if (a_root == reinterpret_cast<std::uintptr_t>(root) && (Config::Get().putAwayWalkThrough || a_force)) {
					RE::bhkWorld::EnableCollision(root, true, true, true);
				}
			}
		}

		void PutAwayShowThese(const std::vector<PutAway::Release>& a_these, const char* a_why)
		{
			for (const auto& one : a_these) {
				if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(one.ref) }; ref && !ref->IsDeleted()) {
					PutAwayShow(*ref, one.root);
				}
			}
			if (!a_these.empty()) {
				putAwayShown += a_these.size();
				REX::INFO("WorkshopSync: shown again, {} pieces of ours put away ({})", a_these.size(), a_why);
			}
		}

		void PutAwayShowAll(const char* a_why)
		{
			PutAwayShowThese(putAway.All(), a_why);
		}

		bool PutsAwayAt(std::uint32_t a_bench)
		{
			if (a_bench == 0 || !Config::Get().putAwayOwnSettlements || !HostRules::InSession()) {
				return false;
			}
			const auto runner = RunnerOf(a_bench);
			return runner != 0 ? runner != ourId : PutAwayActive() && hostSettlements.Owns(a_bench);
		}

		bool PutAwayPieceOf(RE::TESObjectREFR& a_ref, std::uint32_t a_bench);

		bool PutAwayEligibleHere(RE::TESObjectREFR& a_ref)
		{
			const auto bench = BenchOf(a_ref);
			const auto id = bench ? bench->GetFormID() : 0;
			return id != 0 && PutsAwayAt(id) && PutAwayPieceOf(a_ref, id);
		}

		// Whether a piece found in a host-owned workbench's list is one of ours to put away: built before the session, ours, standing
		// (whether it is put away is PutAwayCovered's too).
		bool PutAwayPieceOf(RE::TESObjectREFR& a_ref, std::uint32_t a_bench)
		{
			if (a_ref.As<RE::Actor>()) {
				return false;  // no actor is culled here: our runtime settlers, robots and turrets are SettlersAwayFrame's
			}
			const auto piece = PieceOf(a_ref);
			return piece.bench == a_bench && PutAway::Eligible({ .ref = piece.ref, .bench = piece.bench, .buildable = piece.buildable, .copy = piece.copy, .off = piece.off,
										 .madeNow = IsPendingPiece(piece.ref) || keptOwnPieces.contains(piece.ref) },
				true);
		}

		// Whether one of the pieces of whoever runs the settlement (our copy of it) of the same base, at the same workbench, stands at the piece's spot
		// (PutAway::COVER_TOLERANCE): only then does hiding ours leave no hole.
		bool PutAwayCovered(RE::TESObjectREFR& a_ref, std::uint32_t a_bench)
		{
			const auto tes = RE::TES::GetSingleton();
			if (!tes) {
				return false;
			}
			const PutAway::Spot        piece{ BaseIdOf(a_ref), a_bench, a_ref.data.location.x, a_ref.data.location.y, a_ref.data.location.z };
			const auto                 runner = RunnerOf(a_bench);
			std::vector<PutAway::Spot> stand;
			const RE::NiPoint3         at = a_ref.data.location;
			tes->ForEachReferenceInRange(at, PutAway::COVER_TOLERANCE * 2.0f, [&](RE::TESObjectREFR* a_other) {
				if (a_other && a_other != &a_ref && (a_other->GetFormID() >> 24) == 0xFF && !a_other->IsDisabled() && !a_other->IsDeleted() && IsCopy(a_other) &&
					!InGraveyard(a_other)) {
					// (a copy is linked to no workbench: the workbench its report named is kept beside it, and only the pieces of whoever runs it count)
					std::uint32_t bench = 0;
					{
						std::scoped_lock l{ copyIdsLock };
						bench = (runner != 0 ? CopyOfPlayers(a_other->GetFormID(), runner) : HostsCopy(a_other->GetFormID())) ? copyBenches.Of(a_other->GetFormID()) : 0;
					}
					stand.push_back({ BaseIdOf(*a_other), bench, a_other->data.location.x, a_other->data.location.y, a_other->data.location.z });
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return PutAway::Covered(piece, stand);
		}

		void PutAwayFrame(Clock::time_point a_now)
		{
			const auto hosted = PutAwayBenches();
			if (hosted.empty()) {
				if (putAway.Size() > 0) {
					PutAwayShowAll(Config::Get().putAwayOwnSettlements ? "nobody else's settlements any more" : "bPutAwayOwnSettlements is off");
				}
				return;
			}
			if (a_now < nextPutAway) {
				return;
			}
			nextPutAway = a_now + PUT_AWAY_EVERY;
			std::vector<std::uint32_t> looked;
			std::size_t                budget = PutAway::PER_FRAME;
			bool                       whole = true;
			putAway.Begin();
			for (const auto id : hosted) {
				const RE::NiPointer<RE::TESObjectREFR> bench{ SaveGuard::LookUp<RE::TESObjectREFR>(id) };
				if (!bench) {
					continue;
				}
				if (!IsWorkbenchAnchor(bench.get())) {
					continue;  // not a workbench to us: its pieces are not read
				}
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				std::vector<RE::NiPointer<RE::TESObjectREFR>> items;
				if (children) {
					for (const auto& child : children->linkedChildren) {
						if (child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD) {
							if (auto ref = child.REFR.get(); ref && !Protocol::IsShareableRef(ref->GetFormID())) {
								items.push_back(std::move(ref));
							}
						}
					}
				}
				// ...and the pieces our game made in the bench's own cell that are linked to it, listed or not (a piece linked by the
				// console, as the rig does, is not always in the list; a built one is: this only adds)
				if (const auto cell = bench->GetParentCell()) {
					std::vector<std::uint32_t> made;
					{
						const RE::BSAutoLock l{ cell->spinLock };
						for (const auto& ref : cell->references) {
							if (ref && (ref->GetFormID() >> 24) == 0xFF) {
								made.push_back(ref->GetFormID());
							}
						}
					}
					for (const auto made_id : made) {
						if (std::ranges::any_of(items, [&](const auto& a_item) { return a_item->GetFormID() == made_id; })) {
							continue;
						}
						if (auto ref = RE::NiPointer<RE::TESObjectREFR>{ SaveGuard::LookUp<RE::TESObjectREFR>(made_id) }) {
							items.push_back(std::move(ref));
						}
					}
				}
				looked.push_back(id);
				for (const auto& item : items) {
					if (!PutAwayPieceOf(*item, id) || !PutAwayCovered(*item, id)) {
						continue;
					}
					const auto root = item->Get3D();
					if (putAway.Want(item->GetFormID(), id, reinterpret_cast<std::uintptr_t>(root))) {
						++putAwayDone;
						if (!putAwayNoted) {
							putAwayNoted = true;
							Hud::Notify(Text::Get("workshop.putaway"));
						}
						PutAwayHide(*item, true, Config::Get().putAwayWalkThrough);
						if (--budget == 0) {
							whole = false;  // the rest next frame (what is told already costs nothing then)
							break;
						}
					} else if (root) {
						PutAwayHide(*item, true, false);
					}
				}
				if (!whole) {
					break;
				}
			}
			if (!whole) {
				nextPutAway = a_now;  // not a whole look: nothing is shown again on it either
				return;
			}
			PutAwayShowThese(putAway.End(looked, hosted), "no longer listed or no longer another player's");
			for (const auto& [bench, count] : putAway.Changed()) {
				REX::INFO("WorkshopSync: put away {} of our own pieces at workbench {:08X} while another player's settlement stands in the session", count, bench);
			}
		}

		// ---- Our own settlers made at run time at the host's settlements, put away for the session (PutAway::Settlers) ----
		//
		// In a friend's game while the pieces are put away (PutAwayActive): every settler our game made at run time and linked
		// to one of the host's settlements (a beacon's recruit of our own save, the Castle siege's Defenders our own run of it
		// made at its 10) is disabled, so the host's settlers (plugin NPCs mirrored, its runtime ones as settler spawns) are the
		// settlement's only ones here. Looked for twice a second in the workbench's linked children and among the actors in high
		// process linked there. Only a persistent reference in an attached cell is put away (PutAway::SettlerEligible), and it is
		// let go the moment either stops (SettlersGuardFrame, every frame; SettlersCellDetaching, at its cell's pre-detach event),
		// so it is always in memory, reachable by BeforeSave, while it is disabled by us: no save holds one we disabled. Shown
		// again (enabled) as the session ends, the host's game goes, the workbench stops being the host's or the switch goes off;
		// forgotten (not touched) when the world goes. Only our own disable is undone: a Disable of the game's on one we hold
		// (ActorDisableHook) makes it the game's.

		constexpr std::uint32_t DISABLED_FLAG = 1u << 11;  // TESForm::formFlags: the reference is disabled (TESForm::IsDisabled)

		thread_local bool ourSettlerDisable = false;  // the Disable call under way is ours (DisableOurSettler), not the game's

		// The engine's side of PutAway::Settlers' flag work (BeforeSave, AfterSave, Detaching). settlersAwayLock held.
		struct SettlerFlags
		{
			RE::NiPointer<RE::TESObjectREFR> Ref(std::uint32_t a_ref) const
			{
				const auto it = settlersAwayHandles.find(a_ref);
				auto       ref = it != settlersAwayHandles.end() ? it->second.get() : RE::NiPointer<RE::TESObjectREFR>{};
				return ref && ref->GetFormID() == a_ref && !ref->IsDeleted() ? ref : RE::NiPointer<RE::TESObjectREFR>{};
			}
			bool Disabled(std::uint32_t a_ref) const
			{
				const auto ref = Ref(a_ref);
				return ref && ref->IsDisabled();
			}
			void ClearDisabled(std::uint32_t a_ref) const
			{
				if (const auto ref = Ref(a_ref)) {
					std::atomic_ref<std::uint32_t>{ ref->formFlags }.fetch_and(~DISABLED_FLAG);
				}
			}
			void SetDisabled(std::uint32_t a_ref) const
			{
				if (const auto ref = Ref(a_ref)) {
					std::atomic_ref<std::uint32_t>{ ref->formFlags }.fetch_or(DISABLED_FLAG);
				}
			}
		};

		// The engine's side of PutAway::Holds: a reference kept persistent by our own word, its own base object as the owner (as
		// Equipment::HoldFrame), so our letting go never takes the game's own hold off. Main thread, settlersAwayLock not held.
		struct SettlerKeeper
		{
			RE::NiPointer<RE::TESObjectREFR> Ref(std::uint32_t a_ref) const
			{
				const auto it = settlersHeldRefs.find(a_ref);
				auto       ref = it != settlersHeldRefs.end() ? it->second.first.get() : RE::NiPointer<RE::TESObjectREFR>{};
				return ref && ref->GetFormID() == a_ref && !ref->IsDeleted() ? ref : RE::NiPointer<RE::TESObjectREFR>{};
			}
			bool Gone(std::uint32_t a_ref) const { return !Ref(a_ref); }
			bool Disabled(std::uint32_t a_ref) const
			{
				const auto ref = Ref(a_ref);
				return ref && ref->IsDisabled();
			}
			bool Persistent(std::uint32_t a_ref) const
			{
				const auto ref = Ref(a_ref);
				return ref && (ref->formFlags & PERSISTENT_FLAG) != 0;
			}
			void Hold(std::uint32_t a_ref) const
			{
				const auto ref = Ref(a_ref);
				const auto owner = ref ? RE::TESForm::GetFormByID(settlersHeldRefs.at(a_ref).second) : nullptr;
				if (const auto manager = RE::BGSDynamicPersistenceManager::GetSingleton(); manager && owner) {
					manager->PromoteReference(ref.get(), owner);
				}
			}
			void LetGo(std::uint32_t a_ref) const
			{
				const auto ref = Ref(a_ref);
				const auto owner = ref ? RE::TESForm::GetFormByID(settlersHeldRefs.at(a_ref).second) : nullptr;
				if (const auto manager = RE::BGSDynamicPersistenceManager::GetSingleton(); manager && owner) {
					manager->DemoteReference(ref.get(), owner, false);
				}
			}
		};

		// Before our first disable of one. False: the engine doesn't keep it, it is left standing.
		bool HoldOurSettler(RE::Actor& a_actor)
		{
			const auto id = a_actor.GetFormID();
			if (!settlersHolds.Has(id)) {  // (one still waiting to be let go of keeps the owner it was held with)
				const auto base = a_actor.GetObjectReference();
				settlersHeldRefs[id] = { a_actor.GetHandle(), base ? base->GetFormID() : 0 };
			}
			SettlerKeeper keeper;
			if (settlersHolds.Take(id, keeper)) {
				return true;
			}
			settlersHeldRefs.erase(id);
			return false;
		}

		// One let go of: our hold goes too, once it is enabled (a_games: the game's own disable, left as it is).
		void LetGoOfSettler(std::uint32_t a_id, bool a_games)
		{
			SettlerKeeper keeper;
			settlersHolds.Release(a_id, a_games, keeper);
			if (!settlersHolds.Has(a_id)) {
				settlersHeldRefs.erase(a_id);
			}
		}

		void DisableOurSettler(RE::Actor& a_actor)
		{
			ourSettlerDisable = true;
			a_actor.Disable();
			ourSettlerDisable = false;
		}

		void SettlersShowThese(const std::vector<PutAway::SettlerRelease>& a_these, const char* a_why);

		// ---- Those put away still count in our own world's figures (PutAwayCount.h) ----

		// The recount's count of the references linked to a workbench (+3A71D0): (the workbench's linked children, the
		// workbench, the workshop item keyword).
		using CountLinkedFn = void (*)(void*, RE::TESObjectREFR**, RE::BGSKeyword*);
		CountLinkedFn originalCountLinked = nullptr;

		struct AwayCounted
		{
			RE::NiPointer<RE::TESObjectREFR> ref;
			PutAwayCount::Facts              facts;
		};

		// Those of ours put away at the workbench, held, with their flags now. The lock is let go before the game is called.
		std::vector<AwayCounted> AwayToCount(std::uint32_t a_bench)
		{
			std::vector<AwayCounted> out;
			std::scoped_lock         l{ settlersAwayLock };
			for (const auto id : settlersAway.OursAt(a_bench)) {
				if (auto ref = SettlerFlags{}.Ref(id)) {
					const bool disabled = ref->IsDisabled();
					out.push_back({ std::move(ref), { .ours = true, .disabledBefore = disabled } });
				}
			}
			return out;
		}

		// On whichever thread recounts: a script's RecalculateResources comes on a script thread, the rest on the main one. It
		// does for each of ours what the game's count does for one it counts, and touches no flag.
		void CountLinkedHook(void* a_children, RE::TESObjectREFR** a_bench, RE::BGSKeyword* a_item)
		{
			const auto bench = a_bench ? *a_bench : nullptr;
			auto       away = bench && a_item ? AwayToCount(bench->GetFormID()) : std::vector<AwayCounted>{};
			originalCountLinked(a_children, a_bench, a_item);
			if (away.empty()) {
				return;
			}
			const auto data = RE::TESDataHandler::GetSingleton();
			if (!data) {
				return;
			}
			using asked_t = char (*)(RE::TESObjectREFR*);
			using add_t = std::uint64_t (*)(void**, RE::ActorValueInfo*);
			static REL::Relocation<asked_t> countsThere{ COUNTS_FOR_BENCH };
			static REL::Relocation<add_t>   addResource{ ADD_RESOURCE };
			for (auto& one : away) {
				one.facts.linked = LinkedTargets::Linked(*one.ref, a_item) == bench;
				one.facts.disabledAfter = one.ref->IsDisabled();
				one.facts.deleted = one.ref->IsDeleted();
				RE::TESObjectREFR* piece = one.ref.get();
				if (!PutAwayCount::Adds(one.facts) || countsThere(piece) == 0) {
					continue;
				}
				std::array<void*, 2> pair{ static_cast<void*>(&piece), static_cast<void*>(a_bench) };
				for (const auto value : data->GetFormArray<RE::ActorValueInfo>()) {
					if (value && PutAwayCount::CountsValue(static_cast<std::int32_t>(value->avType.underlying()), static_cast<std::uint32_t>(value->flags.underlying())) &&
						addResource(pair.data(), value) == 0) {
						break;
					}
				}
				settlersCounted.fetch_add(1, std::memory_order_relaxed);
			}
		}

		void RecountBench(RE::TESObjectREFR& a_bench);

		std::uint64_t SettlersNowMs()
		{
			return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
		}

		// Checked before every frame's game work, in a session or out of it, until none is due. Only a workbench whose cell is
		// attached: the game's own recount of a settlement that isn't loaded comes to 0. One left keeps its last figures.
		void SettlersRecountCheck()
		{
			settlersRecountPosted = false;
			for (const auto id : settlersRecounts.Take(SettlersNowMs())) {
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(id);
				if (IsWorkbenchAnchor(bench) && bench->parentCell && bench->parentCell->IsAttached()) {
					RecountBench(*bench);
					++settlersRecounted;
				}
			}
			if (!settlersRecounts.Empty()) {
				settlersRecountPosted = true;
				MainThread::Post(&SettlersRecountCheck);
			}
		}

		void SettlersAskRecount(std::uint32_t a_bench)
		{
			settlersRecounts.Ask(a_bench, SettlersNowMs());
			if (!settlersRecountPosted && !settlersRecounts.Empty()) {
				settlersRecountPosted = true;
				MainThread::Post(&SettlersRecountCheck);
			}
		}

		// One let go while our disable of it was still queued stays in the book until it lands (PutAway::Settlers::Landed):
		// checked before every frame's game work (MainThread::Post, in a session or out of it) until none is left. So is one whose
		// Enable has not landed: our hold on it goes then (PutAway::Holds::Check).
		void SettlersLandingCheck()
		{
			std::vector<PutAway::SettlerRelease> landed;
			{
				std::scoped_lock l{ settlersAwayLock };
				settlersLandingPosted = false;
				SettlerFlags flags;
				landed = settlersAway.Landed(flags);
			}
			if (settlersHolds.Waiting() != 0) {
				std::unordered_set<std::uint32_t> games;
				{
					std::scoped_lock l{ settlersAwayLock };
					for (const auto& [id, when] : settlersGameDisabling) {
						games.insert(id);
					}
				}
				SettlerKeeper keeper;
				settlersHolds.Check(keeper, [&](std::uint32_t a_ref) { return games.contains(a_ref); });
				std::erase_if(settlersHeldRefs, [](const auto& a_one) { return !settlersHolds.Has(a_one.first); });
			}
			SettlersShowThese(landed, "our disable landed after it was let go");
		}

		void SettlersWatchLanding()
		{
			{
				std::scoped_lock l{ settlersAwayLock };
				if (settlersLandingPosted || (settlersAway.Releasing() == 0 && settlersHolds.Waiting() == 0)) {
					return;
				}
				settlersLandingPosted = true;
			}
			MainThread::Post(&SettlersLandingCheck);
		}

		void SettlersShowThese(const std::vector<PutAway::SettlerRelease>& a_these, const char* a_why)
		{
			std::size_t shown = 0, leftGames = 0;
			for (const auto& one : a_these) {
				SettlersAskRecount(one.bench);
				RE::ObjectRefHandle handle;
				{
					std::scoped_lock l{ settlersAwayLock };
					if (const auto it = settlersAwayHandles.find(one.ref); it != settlersAwayHandles.end()) {
						handle = it->second;
						settlersAwayHandles.erase(it);
					}
				}
				const auto ref = handle.get();
				if (!ref || ref->GetFormID() != one.ref || ref->IsDeleted()) {
					LetGoOfSettler(one.ref, false);  // gone: only forgotten
					continue;
				}
				if (one.flagCleared) {
					// Cleared by hand for a save or its cell's detach: set back, so the engine's Enable sees it disabled (or, the
					// game's disable since, so it stays as the game left it).
					std::atomic_ref<std::uint32_t>{ ref->formFlags }.fetch_or(DISABLED_FLAG);
				}
				if (!one.enable) {
					++leftGames;  // the game's own disable since ours: never ours to switch on
					LetGoOfSettler(one.ref, true);
					continue;
				}
				if (ref->IsDisabled()) {
					ref->Enable(false);
					++shown;
				}
				LetGoOfSettler(one.ref, false);
			}
			if (!a_these.empty()) {
				settlersShownAgain += shown;
				settlersLeftGames += leftGames;
				REX::INFO("WorkshopSync: {} of our own settlers put away at the host's settlements are let go ({}; {} shown again, {} left as the game's own disable left them)",
					a_these.size(), a_why, shown, leftGames);
			}
			SettlersWatchLanding();  // any let go with our disable still queued: enabled once it lands
		}

		void SettlersShowAll(const char* a_why)
		{
			std::vector<PutAway::SettlerRelease> all;
			{
				std::scoped_lock l{ settlersAwayLock };
				all = settlersAway.All();
			}
			SettlersShowThese(all, a_why);
		}

		// The world they stood in is gone: what our book names is the old world's, and the loaded save holds them standing.
		void SettlersForgetWorld()
		{
			std::scoped_lock l{ settlersAwayLock };
			settlersAway.Forget();
			settlersAwayHandles.clear();
			settlersTemporarySeen.clear();
			settlersDroppedSeen.clear();
			settlersSwitchesSeen.clear();
			robotsBefore.Loaded();
			settlersRecounts.Clear();
			settlersGameDisabling.clear();
			settlersHolds.Forget();
			settlersHeldRefs.clear();
		}

		// The game (a script, the console, the engine) called Disable on an actor: one we hold is the game's from then on.
		// The game's Disable calls on our runtime actors lately, held or not (Judge's a_gameDisabling): its disable is queued, the
		// flag comes on a moment later. A note goes when a look sees the flag on, or ages out.
		constexpr auto        GAME_DISABLING_FOR = std::chrono::seconds(10);
		constexpr std::size_t GAME_DISABLING_MAX = 1024;

		void SettlerGameDisabled(std::uint32_t a_id)
		{
			if (!Protocol::IsSpawnRef(a_id)) {
				return;
			}
			const auto    now = Clock::now();
			bool          held = false;
			std::uint64_t count = 0;
			{
				std::scoped_lock l{ settlersAwayLock };
				if (settlersGameDisabling.size() >= GAME_DISABLING_MAX) {
					std::erase_if(settlersGameDisabling, [&](const auto& a_note) { return now - a_note.second >= GAME_DISABLING_FOR; });
				}
				if (settlersGameDisabling.size() < GAME_DISABLING_MAX || settlersGameDisabling.contains(a_id)) {
					settlersGameDisabling[a_id] = now;
				}
				held = settlersAway.GameDisabled(a_id);
				if (held) {
					count = ++settlersGameDisabled;
				}
			}
			if (held && count <= 16) {
				REX::INFO("WorkshopSync: our settler {:08X}, put away, was disabled by its own game too: the disable is the game's now, and it is not shown again by us", a_id);
			}
		}

		// A cell is about to detach (CellAttachDetachEvent, kPreDetach), before it can unload: those we hold in it are saved
		// standing from here on, whatever the engine keeps of them, and the frame's guard lets them go.
		void SettlersCellDetaching(const RE::TESObjectCELL* a_cell)
		{
			std::scoped_lock l{ settlersAwayLock };
			if (settlersAway.Size() == 0) {
				return;
			}
			std::vector<std::uint32_t> inCell;
			for (const auto& [id, handle] : settlersAwayHandles) {
				const auto ref = handle.get();
				if (ref && ref->parentCell == a_cell) {
					inCell.push_back(id);
				}
			}
			if (inCell.empty()) {
				return;
			}
			SettlerFlags flags;
			const auto   cleared = settlersAway.Detaching(inCell, flags);
			settlersDetached += inCell.size();
			REX::INFO("WorkshopSync: cell {:08X} detaches with {} of our own settlers put away in it ({} with their flag cleared now): let go", a_cell ? a_cell->GetFormID() : 0,
				inCell.size(), cleared);
		}

		class SettlersCellSink :
			public RE::BSTEventSink<RE::CellAttachDetachEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::CellAttachDetachEvent& a_event, RE::BSTEventSource<RE::CellAttachDetachEvent>*) override
			{
				if (a_event.cell && a_event.type == RE::CellAttachDetachEvent::EVENT_TYPE::kPreDetach) {
					SettlersCellDetaching(a_event.cell);
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		SettlersCellSink settlersCellSink;

		// A robot by its live race (a templated record's own race need not say so).
		bool IsRobot(const RE::Actor& a_actor)
		{
			const auto race = a_actor.race;
			return race && static_cast<const RE::BGSKeywordForm*>(race)->HasKeywordString("ActorTypeRobot");
		}

		// Whether it has followed our player. Yes when the faction can't be read: it is then left alone.
		bool WasCompanion(RE::Actor& a_actor)
		{
			const auto been = RE::TESForm::GetFormByID<RE::TESFaction>(StageRules::HAS_BEEN_COMPANION_FACTION);
			return !been || a_actor.IsInFaction(been);
		}

		bool OursPutAway(RE::Actor& a_actor)
		{
			{
				std::scoped_lock l{ settlersAwayLock };
				if (settlersAway.Has(a_actor.GetFormID())) {
					return true;
				}
			}
			return AwaitsPutAway(a_actor);
		}

		// One of a settlement's animals (SettlerSpawns::Animal), if it is linked to a workbench. For the host's sharing and a
		// friend's putting away alike.
		bool IsSettlementAnimal(const RE::Actor& a_actor)
		{
			const auto race = a_actor.race;
			if (!race || (static_cast<std::uint32_t>(race->data.flags) & QuestActors::RACE_ALLOWS_DIALOGUE) != 0) {
				return false;
			}
			SettlerSpawns::AnimalFacts facts{ .creature = true, .vertibird = race->GetFormID() == QuestActors::VERTIBIRD_RACE };
			facts.piece = IsRobot(a_actor) || IsRackBase(a_actor.GetObjectReference()) || IsTurretBase(BaseIdOf(a_actor));
			if (const auto links = a_actor.extraList ? a_actor.extraList->GetByType<RE::ExtraLinkedRef>() : nullptr) {
				for (const auto& link : links->linkedRefs) {
					const auto target = LinkedTargets::Target(link);
					const auto leader = target ? target->As<RE::Actor>() : nullptr;
					facts.led = facts.led || (leader && leader != &a_actor && !leader->IsDead(false) && !leader->IsDeleted());
				}
			}
			return SettlerSpawns::Animal(facts);
		}

		const char* KindName(const PutAway::SettlerFacts& a_facts) { return a_facts.turret ? "turret" : a_facts.robot ? "robot" : a_facts.animal ? "animal" : "settler"; }

		// The facts of one of our actors for PutAway::SettlerEligible, linked to a_bench. a_lookForCover: whether a turret's
		// cover is looked for, a walk over the references near it (never inside another such walk: TurretYields).
		PutAway::SettlerFacts SettlerAwayFacts(RE::Actor& a_actor, std::uint32_t a_bench, bool a_lookForCover = true)
		{
			PutAway::SettlerFacts facts;
			const auto            id = a_actor.GetFormID();
			facts.runtime = Protocol::IsSpawnRef(id);
			if (!facts.runtime) {
				return facts;
			}
			facts.theirs = Spawns::CopyIdOf(id) != 0 || Puppets::IsPuppet(&a_actor) || Puppets::IsRegistered(&a_actor) || PieceActor(a_actor) == BuiltWalk::ActorPiece::kCopy;
			facts.bench = a_bench;
			facts.hostOwns = PutsAwayAt(a_bench);
			facts.alive = !a_actor.IsDead(false) && !a_actor.IsDeleted();
			facts.companion = NpcSync::IsOurCompanion(&a_actor);
			const auto keyword = CommandKeyword();
			facts.commandable = keyword && static_cast<const RE::IKeywordFormBase&>(a_actor).HasKeyword(keyword);
			facts.rack = IsRackBase(a_actor.GetObjectReference());
			facts.robot = IsRobot(a_actor);
			if (facts.robot) {
				facts.wasCompanion = WasCompanion(a_actor);
				facts.madeNow = !robotsBefore.Has(a_bench, id, a_actor.GetHandle().get_handle());
			}
			facts.animal = IsSettlementAnimal(a_actor);
			facts.turret = !facts.robot && IsTurretBase(BaseIdOf(a_actor));
			if (facts.turret && facts.hostOwns) {
				facts.madeNow = IsPendingPiece(id) || keptOwnPieces.contains(id);
				facts.covered = a_lookForCover && PutAwayCovered(a_actor, a_bench);
				facts.powered = IsPowerPieceRef(a_actor) || TiedToPower(a_actor);
			}
			if (facts.robot || facts.turret) {
				std::scoped_lock l{ actorPiecesLock };
				facts.madeNow = facts.madeNow || actorPieces.contains(id);  // reported placed in this session
			}
			if (const auto extra = a_actor.extraList.get()) {
				facts.dropped = extra->HasType(RE::EXTRA_DATA_TYPE::kDroppedItemList);
				facts.switches = extra->HasType(RE::EXTRA_DATA_TYPE::kEnableStateChildren);
			}
			facts.persistent = (a_actor.formFlags & PERSISTENT_FLAG) != 0;
			facts.attached = a_actor.parentCell && a_actor.parentCell->IsAttached();
			{
				std::scoped_lock l{ settlersAwayLock };
				facts.stands = settlersAway.Stands(id);
			}
			return facts;
		}

		// Whether our player may see it now (PutAway::SettlerSeen), by its head's spot.
		bool SettlerInSight(RE::Actor& a_actor)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return true;
			}
			auto       at = a_actor.data.location;
			const auto distance = at.GetDistance(player->data.location);
			at.z += 100.0f;
			const auto screen = RE::HUDMenuUtils::WorldPtToScreenPt3(at);
			return PutAway::SettlerSeen(distance, screen.x, screen.y, screen.z);
		}

		// Every frame: one we hold is let go the moment it could be unloaded (no longer persistent, its cell not attached, its
		// cell detaching), so it is never out of BeforeSave's reach while disabled by us.
		void SettlersGuardFrame()
		{
			std::vector<PutAway::SettlerRelease> go;
			std::vector<std::uint32_t>           forced;  // in an attached cell, but no longer persistent though we hold it
			{
				std::scoped_lock l{ settlersAwayLock };
				if (settlersAway.Size() == 0) {
					return;
				}
				for (const auto id : settlersAway.Detached()) {
					if (auto one = settlersAway.Drop(id)) {
						go.push_back(*one);
					}
				}
				for (const auto id : settlersAway.Refs()) {
					const auto it = settlersAwayHandles.find(id);
					const auto ref = it != settlersAwayHandles.end() ? it->second.get() : RE::NiPointer<RE::TESObjectREFR>{};
					const bool exists = ref && ref->GetFormID() == id;
					const auto cell = exists ? ref->parentCell : nullptr;
					const auto keep = PutAway::Keep(exists, exists && ref->IsDeleted(), exists && (ref->formFlags & PERSISTENT_FLAG) != 0, cell && cell->IsAttached());
					if (keep == PutAway::SettlerKeep::kKeep) {
						continue;
					}
					if (keep == PutAway::SettlerKeep::kRelease && cell && cell->IsAttached() && settlersAway.LeaveStanding(id)) {
						forced.push_back(id);
					}
					if (auto one = settlersAway.Drop(id)) {
						go.push_back(*one);
					}
				}
			}
			settlersGuarded += go.size();
			for (const auto id : forced) {
				REX::WARN("WorkshopSync: our {:08X}, put away, is no longer persistent though we hold it: shown again, and left standing for the session", id);
			}
			SettlersShowThese(go, "its cell detaching or no longer attached, or no longer persistent: let go before it can be unloaded");  // (also when empty: one whose disable is still queued is watched till it lands)
		}

		bool WatchScriptDisables();  // below: a script's and the console's Disable, watched before their already-disabled check

		// Asked inside AtSpot's walk over the references at the spot, so it starts none of its own.
		bool TurretYields(RE::TESObjectREFR& a_ref)
		{
			const auto actor = a_ref.As<RE::Actor>();
			if (!actor || !settlersAwayReady) {
				return false;
			}
			const auto bench = BenchOf(a_ref);
			return bench && PutsAwayAt(bench->GetFormID()) && WatchScriptDisables() && PutAway::Yields(SettlerAwayFacts(*actor, bench->GetFormID(), false));
		}

		void SettlersAwayFrame(Clock::time_point a_now)
		{
			SettlersGuardFrame();
			const auto hosted = PutAwayBenches();
			if (hosted.empty() || !settlersAwayReady || !WatchScriptDisables()) {
				if (settlersAway.Size() > 0) {
					const char* why = !Config::Get().putAwayOwnSettlements ? "bPutAwayOwnSettlements is off" :
					                  hosted.empty()                       ? "nobody else's settlements any more" :
					                  !settlersAwayReady                   ? "Actor's Disable is not hooked" :
					                                                         "the script disable watch was lost";
					SettlersShowAll(why);
				}
				return;
			}
			if (a_now < nextSettlersAway) {
				return;
			}
			nextSettlersAway = a_now + PUT_AWAY_EVERY;
			// Our actors linked to each of those workbenches: the workbench's own list (loaded or not), and the actors in high
			// process (one linked by a script the list may miss).
			std::map<std::uint32_t, std::vector<RE::NiPointer<RE::TESObjectREFR>>> found;
			std::vector<std::uint32_t>                                            looked;
			for (const auto id : hosted) {
				const RE::NiPointer<RE::TESObjectREFR> bench{ SaveGuard::LookUp<RE::TESObjectREFR>(id) };
				if (!bench || !IsWorkbenchAnchor(bench.get())) {
					continue;
				}
				looked.push_back(id);
				auto&      list = found[id];
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				for (const auto& child : children->linkedChildren) {
					if (child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD) {
						if (auto ref = child.REFR.get(); ref && Protocol::IsSpawnRef(ref->GetFormID()) && ref->As<RE::Actor>()) {
							list.push_back(std::move(ref));
						}
					}
				}
			}
			if (const auto lists = RE::ProcessLists::GetSingleton()) {
				for (const auto& handle : lists->highActorHandles) {
					auto ptr = handle.get();
					const auto actor = ptr.get();
					if (!actor || !Protocol::IsSpawnRef(actor->GetFormID())) {
						continue;
					}
					const auto bench = BenchOf(*actor);
					const auto it = bench ? found.find(bench->GetFormID()) : found.end();
					if (it != found.end() && std::ranges::none_of(it->second, [&](const auto& a_ref) { return a_ref.get() == actor; })) {
						it->second.push_back(RE::NiPointer<RE::TESObjectREFR>{ actor });
					}
				}
			}
			for (const auto& [bench, refs] : found) {
				std::vector<PutAway::RobotsBefore::Seen> robots;
				for (const auto& ref : refs) {
					if (const auto actor = ref ? ref->As<RE::Actor>() : nullptr; actor && IsRobot(*actor)) {
						robots.push_back({ actor->GetFormID(), actor->GetHandle().get_handle() });
					}
				}
				robotsBefore.Look(bench, robots);
			}
			const auto    player = RE::PlayerCharacter::GetSingleton();
			std::uint32_t commanded = 0;
			if (player) {
				if (const auto actor = player->actorDoingPlayerCommand.get()) {
					commanded = actor->GetFormID();
				}
			}
			const auto talking = NpcSync::TalkingTo();
			{
				std::scoped_lock l{ settlersAwayLock };
				settlersAway.Begin();
			}
			for (const auto& [bench, refs] : found) {
				for (const auto& ref : refs) {
					const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
					const auto linked = actor ? BenchOf(*actor) : nullptr;
					if (!linked || linked->GetFormID() != bench) {
						continue;
					}
					const auto facts = SettlerAwayFacts(*actor, bench);
					const auto id = actor->GetFormID();
					if (!PutAway::SettlerEligible(facts)) {
						if (PutAway::SettlerOfHost(facts) && !facts.persistent && !facts.turret && settlersTemporarySeen.size() < 4096 && settlersTemporarySeen.insert(id).second &&
							settlersTemporarySeen.size() <= 16) {
							REX::INFO("WorkshopSync: our settler {:08X} at workbench {:08X} is a temporary reference: left standing (one its cell could unload while it is put away would be saved so)",
								id, bench);
						} else if (PutAway::SettlerOfHost(facts) && PutAway::Keepable(facts) && !PutAway::Harmless(facts)) {
							auto& seen = facts.dropped ? settlersDroppedSeen : settlersSwitchesSeen;
							if (seen.size() < 4096 && seen.insert(id).second && seen.size() <= 16) {
								REX::INFO("WorkshopSync: our {} {:08X} at workbench {:08X} is left standing: {}", KindName(facts), id, bench,
									facts.dropped ? "it dropped something, which a disable would delete from our world" : "other references are switched on and off with it");
							}
						}
						continue;
					}
					const bool       busy = PutAway::SettlerBusy((talking != 0 && talking == id) || commanded == id, actor->IsInCombat(), SettlerInSight(*actor));
					PutAway::SettlerDo what;
					{
						std::scoped_lock l{ settlersAwayLock };
						const bool disabled = actor->IsDisabled();
						bool       gameDisabling = false;
						if (const auto note = settlersGameDisabling.find(id); note != settlersGameDisabling.end()) {
							if (disabled || a_now - note->second >= GAME_DISABLING_FOR) {
								settlersGameDisabling.erase(note);  // landed (the flag is on), or aged out
							} else {
								gameDisabling = true;  // the game's disable is queued: not ours to claim
							}
						}
						what = settlersAway.Judge(id, bench, disabled, busy, gameDisabling);
						if (what == PutAway::SettlerDo::kPutAway || what == PutAway::SettlerDo::kAgain) {
							settlersAwayHandles[id] = actor->GetHandle();
						}
					}
					switch (what) {
					case PutAway::SettlerDo::kNone:
						break;
					case PutAway::SettlerDo::kWait:
						++settlersWaits;
						break;
					case PutAway::SettlerDo::kPutAway:
						if (!HoldOurSettler(*actor)) {
							{
								std::scoped_lock l{ settlersAwayLock };
								settlersAway.Refused(id);
								settlersAwayHandles.erase(id);
							}
							if (++settlersRefused <= 16) {
								REX::INFO("WorkshopSync: our {} {:08X} at workbench {:08X} is left standing for the session: the engine doesn't keep it persistent for us", KindName(facts), id, bench);
							}
							break;
						}
						DisableOurSettler(*actor);
						SettlersAskRecount(bench);
						robotsPutAway += facts.robot ? 1 : 0;
						turretsPutAway += facts.turret ? 1 : 0;
						animalsPutAway += facts.animal ? 1 : 0;
						if (++settlersPutAway <= 16) {
							REX::INFO("WorkshopSync: our {} {:08X} '{}' (base {:08X}) at workbench {:08X} is put away for the session: the host's settlement stands here, with the host's settlers",
								KindName(facts), id, NpcNaming::LogName(actor), BaseIdOf(*actor), bench);
						}
						break;
					case PutAway::SettlerDo::kAgain:
						DisableOurSettler(*actor);
						SettlersAskRecount(bench);
						if (++settlersAgain <= 16) {
							REX::INFO("WorkshopSync: our settler {:08X} at workbench {:08X}, put away, was enabled since (its own game's script, or our disable not landed): put away again", id,
								bench);
						}
						break;
					}
				}
			}
			std::vector<PutAway::SettlerRelease>                       ended;
			std::vector<std::pair<std::uint32_t, std::size_t>>         changed;
			{
				std::scoped_lock l{ settlersAwayLock };
				ended = settlersAway.End(looked, hosted);
				changed = settlersAway.Changed();
			}
			SettlersShowThese(ended, "no longer linked there, or no longer the host's");
			for (const auto& [bench, count] : changed) {
				REX::INFO("WorkshopSync: {} of our own settlers made at run time put away at workbench {:08X} while the host's settlement stands in the session", count, bench);
			}
		}

		// Actor's Disable (TESObjectREFR's virtual, slot 0xB0 of RE::VTABLE::Actor[0]): in 1.11.240 it is +C5D0D0 (2229661),
		// which returns at once on a disabled actor, else queues the disable (the flag is set a moment later by the queue's
		// own call of TESObjectREFR::Disable, a direct call that does not come back through this slot). A script's, the
		// console's and the engine's Disable of an NPC come through the slot. Read from the disassembly of 1.11.240, not run.
		constexpr REL::ID     ACTOR_VTABLE{ 1455516 };  // RE::VTABLE::Actor[0]
		constexpr std::size_t DISABLE_SLOT = 0xB0;
		constexpr REL::ID     ACTOR_DISABLE{ 2229661 };  // what the slot holds in 1.11.240

		using DisableFn = void (*)(RE::TESObjectREFR*);
		DisableFn originalActorDisable = nullptr;

		void ActorDisableHook(RE::TESObjectREFR* a_ref)
		{
			if (!ourSettlerDisable && a_ref) {
				SettlerGameDisabled(a_ref->GetFormID());
			}
			originalActorDisable(a_ref);
		}

		// A script's Disable and the console's never reach Actor's Disable on a reference that is disabled already: both read the
		// flag first and stop (seen on the rig: a put-away settler's script Disable was lost). So their entry points are watched
		// too, before that check: the Papyrus natives into the same flag-checking worker, ObjectReference.Disable, DisableNoWait
		// and DisableLinkChain (each native's object given its own copy of its vtable with MarshallAndDispatch, slot 0x16,
		// wrapped), and the console's and scripts' compiled `disable` (the command's execute function in the script functions'
		// table). Each notes the call on the reference it disables (SettlerGameDisabled; DisableLinkChain: each reference down the
		// chain its keyword names, as the worker walks it) and passes it on unchanged. Not watched: the debug console's
		// DisableAllActors. Checked again every 10 s: a plugin that binds one of the natives anew, or patches the command, after
		// our first look drops our wrapper, and the watch then fails closed (nothing put away from then on).
		constexpr std::size_t MARSHALL_SLOT = 0x16;       // NativeFunctionBase::MarshallAndDispatch
		constexpr std::size_t NATIVE_VTABLE_SLOTS = 0x17;  // the slots NativeFunctionBase declares (0x00 to 0x16)
		constexpr std::size_t LINK_CHAIN_MOST = 256;       // references followed down a link chain at most
		constexpr auto        SCRIPT_WATCH_EVERY = std::chrono::seconds(10);

		enum ScriptDisableKind : std::size_t
		{
			kDisable,
			kDisableNoWait,
			kDisableLinkChain,
			kScriptDisableKinds
		};
		constexpr std::array<std::string_view, kScriptDisableKinds> SCRIPT_DISABLE_NAMES{ "Disable", "DisableNoWait", "DisableLinkChain" };

		using MarshallFn = bool (*)(const RE::BSScript::NF_util::NativeFunctionBase*, RE::BSScript::Variable&, RE::BSScript::Internal::VirtualMachine&, std::uint32_t,
			RE::BSScript::Variable&, const RE::BSScript::StackFrame&);

		struct ScriptDisableWatch
		{
			const RE::BSScript::IFunction*                      function = nullptr;
			MarshallFn                                          original = nullptr;
			std::array<std::uintptr_t, NATIVE_VTABLE_SLOTS + 1> vtable{};  // [0]: the RTTI locator, then the slots
		};
		std::array<ScriptDisableWatch, kScriptDisableKinds> scriptDisables;
		RE::SCRIPT_FUNCTION*                                disableCommand = nullptr;
		RE::SCRIPT_FUNCTION::ExecuteFunction_t*             originalDisableCommand = nullptr;
		bool                                                scriptDisablesWatched = false;
		bool                                                scriptDisablesTried = false;
		Clock::time_point                                   nextScriptWatchCheck{};

		bool SameName(const RE::BSFixedString& a_name, std::string_view a_want)
		{
			const auto name = a_name.c_str();
			return name && PutAway::SameNameAnyCase(name, a_want);  // the string pool may hold another case
		}

		// The form a Papyrus object variable stands for (its handle's object, of a_type), or none.
		void* ScriptForm(const RE::BSScript::Variable& a_var, std::uint32_t a_type)
		{
			if (!a_var.is<RE::BSScript::Object>()) {
				return nullptr;
			}
			const auto object = RE::BSScript::get<RE::BSScript::Object>(a_var);
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!object || !vm) {
				return nullptr;
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = object->GetHandle();
			return handles.IsHandleLoaded(handle) ? handles.GetObjectForHandle(a_type, handle) : nullptr;
		}

		template <std::size_t I>
		bool ScriptDisableHook(const RE::BSScript::NF_util::NativeFunctionBase* a_this, RE::BSScript::Variable& a_self, RE::BSScript::Internal::VirtualMachine& a_vm,
			std::uint32_t a_stackID, RE::BSScript::Variable& a_ret, const RE::BSScript::StackFrame& a_frame)
		{
			const auto self = static_cast<RE::TESObjectREFR*>(ScriptForm(a_self, RE::BSScript::GetVMTypeID<RE::TESObjectREFR>()));
			if constexpr (I == kDisableLinkChain) {
				// The references linked down the chain from self by the keyword (the first argument, None: the plain link).
				if (self) {
					RE::BGSKeyword* keyword = nullptr;
					if (a_frame.size > 0) {
						const auto& arg = a_frame.GetStackFrameVariable(0, a_frame.GetPageForFrame());
						keyword = static_cast<RE::BGSKeyword*>(ScriptForm(arg, RE::BSScript::GetVMTypeID<RE::BGSKeyword>()));
					}
					const auto chain = PutAway::LinkChainAfter(self, [&](RE::TESObjectREFR* a_ref) { return LinkedTargets::Linked(*a_ref, keyword); }, LINK_CHAIN_MOST);
					for (const auto ref : chain) {
						SettlerGameDisabled(ref->GetFormID());
					}
				}
			} else if (self) {
				SettlerGameDisabled(self->GetFormID());
			}
			return scriptDisables[I].original(a_this, a_self, a_vm, a_stackID, a_ret, a_frame);
		}

		constexpr std::array<MarshallFn, kScriptDisableKinds> SCRIPT_DISABLE_HOOKS{ &ScriptDisableHook<kDisable>, &ScriptDisableHook<kDisableNoWait>,
			&ScriptDisableHook<kDisableLinkChain> };

		bool DisableCommandHook(const RE::SCRIPT_PARAMETER* a_parameters, const char* a_compiledParams, RE::TESObjectREFR* a_refObject, RE::TESObjectREFR* a_container,
			RE::Script* a_script, RE::ScriptLocals* a_scriptLocals, float& a_returnValue, std::uint32_t& a_offset)
		{
			if (a_refObject) {
				SettlerGameDisabled(a_refObject->GetFormID());
			}
			return originalDisableCommand(a_parameters, a_compiledParams, a_refObject, a_container, a_script, a_scriptLocals, a_returnValue, a_offset);
		}

		// ObjectReference's script type, linked (its functions' table is only read once it is), or none.
		RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> LinkedReferenceType()
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type;
			if (!vm || !vm->GetScriptObjectType(RE::BSFixedString{ "ObjectReference" }, type) || !type || !type->IsLinked()) {
				return {};
			}
			return type;
		}

		// The type's native member function of that name (any case), or none.
		RE::BSScript::IFunction* NativeOf(RE::BSScript::ObjectTypeInfo& a_type, std::string_view a_name)
		{
			const auto funcs = a_type.GetMemberFuncIter();
			for (std::uint32_t i = 0; funcs && i < a_type.GetNumMemberFuncs(); ++i) {
				const auto function = funcs[i].func.get();
				if (function && function->GetIsNative() && SameName(function->GetName(), a_name)) {
					return function;
				}
			}
			return nullptr;
		}

		// Whether every wrapper is still in place: each native still the type's (not bound anew) and still on our vtable, and the
		// command still ours.
		bool ScriptWatchesInPlace()
		{
			const auto type = LinkedReferenceType();
			if (!type || !disableCommand || disableCommand->executeFunction != &DisableCommandHook) {
				return false;
			}
			for (std::size_t i = 0; i < kScriptDisableKinds; ++i) {
				const auto function = NativeOf(*type, SCRIPT_DISABLE_NAMES[i]);
				if (!function || function != scriptDisables[i].function ||
					std::atomic_ref<std::uintptr_t*>{ *reinterpret_cast<std::uintptr_t**>(function) }.load() != &scriptDisables[i].vtable[1]) {
					return false;
				}
			}
			return true;
		}

		// Main thread, once the game's scripts are loaded (the first look in a session): every entry point, or nothing put away;
		// checked again every 10 s, and given up (failing closed) once one is no longer ours.
		bool WatchScriptDisables()
		{
			if (scriptDisablesTried) {
				if (scriptDisablesWatched && Clock::now() >= nextScriptWatchCheck) {
					nextScriptWatchCheck = Clock::now() + SCRIPT_WATCH_EVERY;
					if (!ScriptWatchesInPlace()) {
						scriptDisablesWatched = false;
						REX::WARN("WorkshopSync: a script's Disable or the disable command is no longer watched (another plugin bound or patched it since); our own runtime settlers at the host's settlements are left standing from now on");
					}
				}
				return scriptDisablesWatched;
			}
			scriptDisablesTried = true;
			const auto type = LinkedReferenceType();
			const auto command = RE::SCRIPT_FUNCTION::LocateScriptCommand("Disable");
			if (!type || !command || !command->executeFunction) {
				REX::WARN("WorkshopSync: ObjectReference's script type (linked) or the disable command not found; our own runtime settlers at the host's settlements are left standing");
				return false;
			}
			// Every native found before any is touched.
			std::array<RE::BSScript::IFunction*, kScriptDisableKinds> natives{};
			for (std::size_t i = 0; i < kScriptDisableKinds; ++i) {
				natives[i] = NativeOf(*type, SCRIPT_DISABLE_NAMES[i]);
				if (!natives[i]) {
					REX::WARN("WorkshopSync: ObjectReference's native {} not found; our own runtime settlers at the host's settlements are left standing", SCRIPT_DISABLE_NAMES[i]);
					return false;
				}
			}
			for (std::size_t i = 0; i < kScriptDisableKinds; ++i) {
				auto&      watch = scriptDisables[i];
				auto&      vptrSlot = *reinterpret_cast<std::uintptr_t**>(natives[i]);
				const auto vptr = std::atomic_ref<std::uintptr_t*>{ vptrSlot }.load();
				watch.vtable[0] = vptr[-1];
				std::memcpy(&watch.vtable[1], vptr, sizeof(std::uintptr_t) * NATIVE_VTABLE_SLOTS);
				watch.original = reinterpret_cast<MarshallFn>(vptr[MARSHALL_SLOT]);
				watch.vtable[1 + MARSHALL_SLOT] = reinterpret_cast<std::uintptr_t>(SCRIPT_DISABLE_HOOKS[i]);
				watch.function = natives[i];
				std::atomic_ref<std::uintptr_t*>{ vptrSlot }.store(&watch.vtable[1]);
			}
			disableCommand = command;
			originalDisableCommand = command->executeFunction;
			REL::WriteSafeData(reinterpret_cast<std::uintptr_t>(&command->executeFunction), reinterpret_cast<std::uintptr_t>(&DisableCommandHook));
			scriptDisablesWatched = true;
			nextScriptWatchCheck = Clock::now() + SCRIPT_WATCH_EVERY;
			REX::INFO("WorkshopSync: Papyrus ObjectReference.Disable, DisableNoWait and DisableLinkChain and the disable command watched: a script's disable of a settler we put away is the game's, even on one disabled already");
			return true;
		}

		// The recount's count of a workbench's linked references, with those put away added (CountLinkedHook).
		bool InstallCountAway()
		{
			if (originalCountLinked) {
				return true;
			}
			const auto where = HookChain::Site(RECALCULATE_RESOURCES.id(), PutAwayCount::COUNT_CALL, COUNT_LINKED.address());
			const auto found = HookChain::AtCall(where, COUNT_LINKED.address());
			if (!HookChain::Note(found, "WorkshopSync: the workshop recount's count")) {
				REX::WARN("WorkshopSync: the workshop's recount doesn't count its linked references where 1.11.240 does (another plugin's patch?); our own runtime settlers at the host's settlements are left standing beside the host's, for put away they would not count and our own world would go on gaining more");
				return false;
			}
			auto& trampoline = REL::GetTrampoline();
			if (trampoline.free_size() < CALL_STUB) {
				REX::WARN("WorkshopSync: no room for the workshop recount's hook ({} bytes free); our own runtime settlers at the host's settlements are left standing beside the host's", trampoline.free_size());
				return false;
			}
			originalCountLinked = reinterpret_cast<CountLinkedFn>(found.target);  // first: a script thread may recount as the call is written
			trampoline.write_call<5>(where, reinterpret_cast<void*>(&CountLinkedHook));
			REX::INFO("WorkshopSync: the workshop's recount hooked: our own settlers put away at the host's settlements still count in our own world");
			return true;
		}

		// The Disable hook, the cell-detach sink and the recount's hook. Without all three, none of our settlers is put away: a
		// disable we could not tell from the game's, one we could not let go before its cell unloads, or one that would leave our
		// own world short of a settler, is not ours to make.
		void InstallSettlersAway()
		{
			if (settlersAwayReady) {
				return;
			}
			const auto slot = ACTOR_VTABLE.address() + sizeof(void*) * DISABLE_SLOT;
			const auto current = *reinterpret_cast<const std::uintptr_t*>(slot);
			if (current != ACTOR_DISABLE.address()) {
				REX::WARN("WorkshopSync: Actor's Disable (slot {:X} of {:X}) is {:X}, not 1.11.240's {:X} as read (another plugin's hook?); our own runtime settlers at the host's settlements are left standing",
					DISABLE_SLOT, ACTOR_VTABLE.address(), current, ACTOR_DISABLE.address());
				return;
			}
			if (!InstallCountAway()) {
				return;
			}
			auto& source = RE::CellAttachDetachEventSource::CellAttachDetachEventSourceSingleton::GetSingleton().source;
			source.RegisterSink(&settlersCellSink);
			originalActorDisable = reinterpret_cast<DisableFn>(current);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&ActorDisableHook));
			settlersAwayReady = true;
			REX::INFO("WorkshopSync: Actor's Disable hooked (slot {:X} of {:X}) and cells' detach watched: our own runtime settlers at the host's settlements can be put away for the session",
				DISABLE_SLOT, ACTOR_VTABLE.address());
		}

		// The dev command (wsputaway): what is put away, and a piece hidden or shown by hand for the experiment.
		std::string DescribePutAwayState()
		{
			return std::format("putaway: runners={} ours={} benches={} active={} switch={} walkThrough={} away={} shown={} calls={} keptOwn={} hosted={} settlersAway={} settlersPutAway={} settlersAgain={} settlersShown={} settlersWaits={} settlersSaved={} settlersGameDisabled={} settlersLeftGames={} settlersDetached={} settlersGuarded={} settlersTemporary={} settlersReady={} settlersScriptWatched={} settlersDropped={} settlersSwitches={} robotsPutAway={} turretsPutAway={} settlersHeld={} settlersRefused={} animalsPutAway={} settlersCounted={} settlersRecounted={}",
				RunnersKnown(), RunsAny() ? 1 : 0, PutAwayBenches().size(), PutAwayActive(), Config::Get().putAwayOwnSettlements, Config::Get().putAwayWalkThrough, putAway.Size(), putAwayShown, putAwayDone, keptOwnPieces.size(),
				hostSettlements.Owned().size(), settlersAway.Size(), settlersPutAway, settlersAgain, settlersShownAgain, settlersWaits, settlersSaved,
				settlersGameDisabled, settlersLeftGames, settlersDetached, settlersGuarded, settlersTemporarySeen.size(), settlersAwayReady, scriptDisablesWatched,
				settlersDroppedSeen.size(), settlersSwitchesSeen.size(), robotsPutAway, turretsPutAway, settlersHolds.Size(), settlersRefused, animalsPutAway, settlersCounted.load(std::memory_order_relaxed), settlersRecounted);
		}

		// Whether a plugin's NPC (or any other) is another player's game's to send anywhere (SettlerTransfers::Theirs): a
		// friend's companion, or a settler the host's game names at its settlements (a friend's game under the rule) unless it
		// is our player's own companion. Main thread.
		bool IsTheirs(std::uint32_t a_id, std::uint32_t a_session)
		{
			const bool friends = Companions::FollowsFriend(a_id);
			const bool named = !friends && a_session != 0 && HandsOver() && roster.Names(a_session);
			return SettlerTransfers::Theirs(friends, named && Companions::Ours(a_id), named);
		}

		// The same, every one of them loaded or not, as our game's ids, for the hooks' view. Main thread.
		std::vector<std::uint32_t> TheirNpcs()
		{
			auto out = Companions::FriendsCompanions();
			if (HandsOver()) {
				for (const auto settler : roster.Named()) {
					if (const auto local = NpcSync::LocalRef(settler); local != 0 && SettlerTransfers::Theirs(false, Companions::Ours(local), true)) {
						out.push_back(local);
					}
				}
			}
			return out;
		}

		// The main thread, every frame of a session: the hooks' view (hookView). In workshop mode at a settlement while requests
		// are handed over, the runtime NPCs loaded (and the one our player commands) with the session's facts of each; anywhere
		// else the hooks pass every command on without a look at a settler, so none are named. Everywhere, the plugins' NPCs
		// another player's game holds (TheirNpcs): a settlement menu our dialogue opens for one of them is kept from our scripts.
		void PublishHookView()
		{
			const bool                                 handsOver = HandsOver();
			const auto                                 bench = OpenBench();
			const bool                                 runs = bench != 0 && HostRunsSettlement(bench);
			std::vector<SettlerRequests::HookView::Npc> runtime;
			if (handsOver && bench != 0) {
				const auto name = [&](const RE::Actor* a_actor) {
					const auto id = a_actor ? a_actor->GetFormID() : 0;
					if (Protocol::IsSpawnRef(id)) {  // (one named twice is harmless: the view finds either)
						runtime.push_back({ id, NpcSync::SessionId(id) != 0, Spawns::CopyIdOf(id) != 0 });
					}
				};
				if (const auto player = RE::PlayerCharacter::GetSingleton()) {
					name(player->actorDoingPlayerCommand.get().get());
				}
				if (const auto lists = RE::ProcessLists::GetSingleton()) {
					for (const auto* handles : { &lists->highActorHandles, &lists->middleHighActorHandles }) {
						for (const auto& handle : *handles) {
							name(handle.get().get());
						}
					}
				}
			}
			auto theirs = TheirNpcs();
			std::scoped_lock l{ hookViewLock };
			hookView.Set(handsOver, bench, runs, std::move(runtime), std::move(theirs));
		}

		void SettlersFrame(Clock::time_point a_now)
		{
			OwnSettlementsRound(a_now);
			if (Serves()) {
				SettlementsRound(a_now);
				if (a_now >= nextRosterRound) {
					nextRosterRound = a_now + ROSTER_EVERY;
					auto ours = OurSettlers();
					for (const auto& [bench, settlers] : ours) {
						if (settlers.size() > Protocol::MAX_BENCH_SETTLERS && settlersCutWarned.insert(bench).second) {
							REX::WARN("WorkshopSync: workbench {:08X} has {} settlers, {} over the limit of {} are not named to friends", bench, settlers.size(), settlers.size() - Protocol::MAX_BENCH_SETTLERS, Protocol::MAX_BENCH_SETTLERS);
						}
					}
					for (auto& list : rosterSent.Round(std::move(ours), a_now)) {
						REX::INFO("WorkshopSync: our settlers at workbench {:08X} told to friends: {}", list.bench, list.settlers.size());
						PushShared(Protocol::Encode(list, Protocol::MessageType::kReportSettlers));
					}
				}
			} else if (rosterSent.Benches() > 0) {
				rosterSent.Forget();  // the rule off, or out of the session: the server forgets ours as the host leaves
			}
			if (!Serves() && settlementsSent.Told() > 0) {
				settlementsSent.Forget();
			}
			OfferFrame(a_now);
			TakenFrame(a_now);
			JobsFrame(a_now);
			PublishHookView();
		}

		void SettlersForget(bool a_leaving)
		{
			ownSent.Forget();  // told again, of the world loaded or in the next session
			nextOwnRound = {};
			if (a_leaving) {
				std::scoped_lock l{ runnersLock };
				runners.Clear();
			}
			Offer({});
			TakenForget(a_leaving);
			JobsForget(a_leaving);
			{
				std::scoped_lock l{ hookViewLock };
				hookView.Clear();
			}
			hostRunsOpen.store(0, std::memory_order_release);
			if (a_leaving) {
				roster.Clear();
				rosterSent.Forget();
				hostSettlements.Clear();
				PublishHostSettlements();
				settlementsSent.Forget();
				return;
			}
			settlementsSent.Reload();  // our world's settlements are told again at the next round ("none", if it owns none)
			nextSettlementsRound = {};
			// Our world was loaded: the host's game's settlers named before are the old world's.
			if (Serves() && rosterSent.Benches() > 0) {
				PushShared(Protocol::Encode(Protocol::BenchSettlers{}, Protocol::MessageType::kReportSettlers));
			}
			rosterSent.Forget();
			nextRosterRound = {};
		}

		// What our player's settler is told to use (SettlerRequests::Target).
		SettlerRequests::Target TargetKind(const RE::TESObjectREFR& a_target, std::uint32_t a_bench)
		{
			const auto id = a_target.GetFormID();
			if (IsCopy(&a_target)) {
				if (!KeyOfCopy(id)) {
					return SettlerRequests::Target::kCopy;
				}
				std::scoped_lock l{ copyIdsLock };
				return HostsCopy(id) && copyBenches.Of(id) == a_bench ? SettlerRequests::Target::kHostsPiece : SettlerRequests::Target::kCopy;
			}
			return Protocol::IsRuntimeRef(id) ? SettlerRequests::Target::kOwn : SettlerRequests::Target::kPlaced;
		}

		// What the workshop's script does first when a settler in command mode is given a piece (setDoingFavor(False, False)):
		// the settler's command mode ends. The script doesn't run for a command kept from it, so the plugin ends the mode, a
		// frame later (the engine's give-command still reads its commanded actor after the event). The actor is looked up
		// again then: gone, or without an AI process (unloaded), nothing is done.
		void EndCommandLater(RE::TESObjectREFR& a_settler)
		{
			MainThread::Post([handle = a_settler.GetHandle()]() {
				const auto ref = handle.get();
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (!actor || actor->IsDeleted() || actor->IsDisabled() || !actor->currentProcess) {
					return;
				}
				using func_t = void (*)(RE::Actor*, bool, bool);
				static REL::Relocation<func_t> func{ SET_COMMAND_STATE };
				func(actor, false, false);
			});
		}

		// Our player, in command mode, gave a settler a piece. Whether the command is kept from our game's scripts: asked of
		// the host's game, or refused with a notice (SettlerRequests::OnGive); nothing is assigned here then. The main thread
		// (the hook's own call there, or PostGive).
		bool GiveSettler(RE::TESObjectREFR& a_settler, RE::TESObjectREFR& a_target, std::uint32_t a_bench)
		{
			MainThread::Assert("WorkshopSync::GiveSettler");
			const auto settlerId = a_settler.GetFormID();
			const auto targetId = a_target.GetFormID();
			SettlerRequests::Given given;
			given.command = SettlerRequests::COMMAND_ASSIGN;
			given.hasTarget = true;
			given.handsOver = HandsOver();  // (posted from the hook a frame ago: the session may have gone since)
			given.bench = a_bench;  // where the command was given (workshop mode may have closed since a posted one)
			given.hostRuns = given.bench != 0 && HostRunsSettlement(given.bench);
			const auto session = a_settler.As<RE::Actor>() ? NpcSync::SessionId(settlerId) : 0;
			given.settlerShared = session != 0;
			given.settlerCopy = Spawns::CopyIdOf(settlerId) != 0;
			given.target = TargetKind(a_target, given.bench);
			given.editAllowed = EditAllowed();
			given.pending = requests.IsPending(settlerId);
			const auto decision = SettlerRequests::OnGive(given);
			if (decision.give == SettlerRequests::Give::kEngine) {
				return false;
			}
			EndCommandLater(a_settler);
			if (decision.give == SettlerRequests::Give::kRefuse) {
				++assignsNotAsked;
				REX::INFO("WorkshopSync: our player's job at {:08X} for the settler {:08X} at workbench {:08X} is neither given here nor asked of the host ({})", targetId, settlerId,
					given.bench, decision.notice);
				Hud::Notify(Text::Get(decision.notice));
				return true;
			}
			Protocol::WorkshopRequest request;
			request.seq = 1;  // the real number once the request is known to be sendable
			request.op = Protocol::WorkshopRequestOp::kAssign;
			request.workshop = given.bench;
			const auto key = KeyOfCopy(targetId);
			request.target = given.target == SettlerRequests::Target::kHostsPiece && key ? key->second : targetId;  // the host's own reference
			request.settler = session;
			const auto seq = Protocol::IsValid(request) ? requests.Open(Protocol::WorkshopRequestOp::kAssign, settlerId, given.bench, Clock::now()) : std::nullopt;
			if (!seq) {
				++assignsNotAsked;
				Hud::Notify(Text::Get("workshop.shared.assign_refused"));
				return true;
			}
			request.seq = *seq;
			PushShared(request);
			++assignsAsked;
			REX::INFO("WorkshopSync: our player's job for the settler {:08X} (the session's {:08X}) at the host's {:08X} (ours {:08X}), workbench {:08X}, asked of the host as request {} (nothing assigned here)",
				settlerId, session, request.target, targetId, given.bench, *seq);
			return true;
		}

		// Off the main thread: whether the give-command may go on to the engine at once, from the hooks' view and the locked copy
		// sets alone (SettlerRequests::PassesNow): false keeps it for the main thread to decide (PostGive).
		bool GivePassesNow(const RE::TESObjectREFR& a_settler, const RE::TESObjectREFR& a_target, std::uint32_t a_bench)
		{
			SettlerRequests::Given given;
			given.command = SettlerRequests::COMMAND_ASSIGN;
			given.hasTarget = true;
			given.bench = a_bench;
			given.editAllowed = EditAllowed();
			// What the rules ask of the target is only whether it is a copy (kHostsPiece and kCopy alike keep the event): the
			// copy set, under its lock. kOwn stands for every other.
			given.target = IsCopy(&a_target) ? SettlerRequests::Target::kCopy : SettlerRequests::Target::kOwn;
			std::optional<bool>                           runs;
			std::optional<SettlerRequests::HookView::Npc> settler;
			{
				std::scoped_lock l{ hookViewLock };
				given.handsOver = hookView.HandsOver();
				runs = hookView.HostRuns(given.bench);
				settler = hookView.Settler(a_settler.GetFormID(), a_settler.As<RE::Actor>() != nullptr);
			}
			given.hostRuns = runs.value_or(false);
			given.settlerShared = settler && settler->shared;
			given.settlerCopy = settler && settler->copy;
			return SettlerRequests::PassesNow(given, runs.has_value(), settler.has_value());
		}

		// A command kept from the engine off the main thread, decided there: dropped if a load came between or either reference
		// changed; else GiveSettler as ever, and where that finds the game's own path after all (the view was a frame old), the
		// engine's event sent then, as the hook would have (the scripts get it a frame later).
		void PostGive(const RE::NiPointer<RE::TESObjectREFR>& a_actor, const RE::NiPointer<RE::TESObjectREFR>& a_target, std::uint32_t a_command, std::uint32_t a_bench)
		{
			const auto actorId = a_actor->GetFormID();
			const auto actorBase = a_actor->GetObjectReference();
			const auto targetId = a_target->GetFormID();
			const auto targetBase = a_target->GetObjectReference();
			const auto generation = loadGeneration.load();
			if (settlerPosted.fetch_add(1) < 4) {
				REX::INFO("WorkshopSync: our player's job at {:08X} for {:08X} came off the main thread: decided there, at the next frame", targetId, actorId);
			}
			MainThread::Post([actor = a_actor, target = a_target, a_command, a_bench, actorId, actorBase, targetId, targetBase, generation]() mutable {
				const bool sameWorld = generation == loadGeneration.load();
				const bool actorSame = sameWorld && StillSame(actor.get(), actorId, actorBase, true);
				if (!actorSame || !StillSame(target.get(), targetId, targetBase, true)) {
					++assignsNotAsked;
					if (actorSame) {
						EndCommandLater(*actor);  // only the piece went: the settler's command mode ends, as our scripts' own first step would
					}
					if (settlerDropped.fetch_add(1) < 4) {
						REX::INFO("WorkshopSync: our player's job at {:08X} for {:08X} dropped: a load came between, or one of them went, before the main thread ran it", targetId, actorId);
					}
					return;
				}
				if (!HandsOver()) {
					// The hook kept it while requests were handed over (the view said so): the session, or the host's game, went
					// since. Neither asked nor given here (our scripts never get a job our player gave at the host's settlement).
					++assignsNotAsked;
					settlerDropped.fetch_add(1);
					EndCommandLater(*actor);
					REX::INFO("WorkshopSync: our player's job at {:08X} for {:08X} dropped: the host's game went before the main thread ran it", targetId, actorId);
					Hud::Notify(Text::Get("workshop.shared.assign_host_away"));
					return;
				}
				if (GiveSettler(*actor, *target, a_bench)) {
					return;
				}
				if (++settlerLate <= 4) {
					REX::INFO("WorkshopSync: our player's job at {:08X} for {:08X} is our game's own after all: its event sent to our scripts now", targetId, actorId);
				}
				originalGiveCommand(actor, target, a_command);
			});
		}

		// PlayerCharacter's give-command's call of the event's sender, in both games. Only workshop mode's assignment at a
		// settlement the host's game runs is kept from the scripts; everything else goes on as the game has it. On the main
		// thread (a command outside workshop mode, the player's activation) decided at once; on any other (workshop mode's
		// Accept, the UI's thread: the rig, 2026-11-12) passed on at once only where the view says it is the game's own,
		// else kept and decided on the main thread (PostGive).
		void GiveCommandHook(RE::NiPointer<RE::TESObjectREFR>& a_actor, RE::NiPointer<RE::TESObjectREFR>& a_target, std::uint32_t a_command)
		{
			if (a_command == SettlerRequests::COMMAND_ASSIGN && a_actor && a_target) {
				if (MainThread::IsMain()) {
					if (HandsOver() && GiveSettler(*a_actor, *a_target, OpenBench())) {
						return;
					}
				} else if (const auto bench = OpenBench(); !GivePassesNow(*a_actor, *a_target, bench)) {
					PostGive(a_actor, a_target, a_command, bench);
					return;
				}
			}
			originalGiveCommand(a_actor, a_target, a_command);
		}

		// Our player's pick in a settlement menu: the caravan menu of workshop mode's Supply Line or Move, or the one a dialogue,
		// a scene or a companion's dismissal opens (the same menu, SettlerTransfers.h). For a settler at a settlement the host's
		// game runs, asked of the host's game, or refused here; for another player's NPC anywhere, refused here; nothing is sent
		// anywhere by our game. False: the game's own path. The main thread (the hook's own call there, or PostPick).
		bool PickTransfer(RE::TESObjectREFR& a_settler, RE::BGSLocation* a_location, SettlerTransfers::Action a_action, std::uint32_t a_bench, bool a_listedFromHost)
		{
			MainThread::Assert("WorkshopSync::PickTransfer");
			const auto              settlerId = a_settler.GetFormID();
			SettlerTransfers::Picked picked;
			picked.action = a_action;
			picked.bench = a_bench;  // where the pick was made (workshop mode may have closed since a posted one)
			picked.hostRuns = picked.bench != 0 && HostRunsSettlement(picked.bench);
			const auto session = a_settler.As<RE::Actor>() ? NpcSync::SessionId(settlerId) : 0;
			picked.settlerShared = session != 0;
			picked.settlerCopy = Spawns::CopyIdOf(settlerId) != 0;
			picked.theirs = IsTheirs(settlerId, session);
			const auto location = a_location ? a_location->GetFormID() : 0;
			picked.destination = location != 0 && (location >> 24) != 0xFF;
			picked.editAllowed = EditAllowed();
			picked.pending = requests.IsPending(settlerId);
			picked.listedFromHost = a_listedFromHost;
			picked.handsOver = HandsOver();
			const auto decision = SettlerTransfers::OnPick(picked);
			if (decision.pick == SettlerTransfers::Pick::kEngine) {
				return false;
			}
			if (decision.pick == SettlerTransfers::Pick::kRefuse && decision.notice == SettlerTransfers::SEND_THEIRS) {
				++theirsKept;
				REX::INFO("WorkshopSync: our game's settlement menu picked {:08X} for {:08X} (another player's: {}; workbench {:08X}): not sent to our scripts, the NPC stays where its own game has it",
					location, settlerId, picked.settlerCopy ? "our copy of their runtime NPC" : Companions::FollowsFriend(settlerId) ? "a friend's companion" : "a settler the host's game names", picked.bench);
				Hud::Notify(Text::Get(decision.notice));
				return true;
			}
			if (decision.pick == SettlerTransfers::Pick::kRefuse) {
				++transfersNotAsked;
				REX::INFO("WorkshopSync: our player's {} for the settler {:08X} at workbench {:08X} to {:08X} is neither sent here nor asked of the host ({})",
					Protocol::OpName(SettlerTransfers::OpOf(a_action)), settlerId, picked.bench, location, decision.notice);
				Hud::Notify(Text::Get(decision.notice));
				return true;
			}
			Protocol::WorkshopRequest request;
			request.seq = 1;  // the real number once the request is known to be sendable
			request.op = SettlerTransfers::OpOf(a_action);
			request.workshop = picked.bench;
			request.target = location;
			request.settler = session;
			const auto seq = Protocol::IsValid(request) ? requests.Open(request.op, settlerId, picked.bench, Clock::now()) : std::nullopt;
			if (!seq) {
				++transfersNotAsked;
				Hud::Notify(Text::Get("workshop.shared.transfer_refused"));
				return true;
			}
			request.seq = *seq;
			PushShared(request);
			++transfersAsked;
			REX::INFO("WorkshopSync: our player's {} for the settler {:08X} (the session's {:08X}) at workbench {:08X} to location {:08X} asked of the host as request {} (nothing sent here)",
				Protocol::OpName(request.op), settlerId, session, picked.bench, location, *seq);
			return true;
		}

		SettlerTransfers::Action ActionOfKeyword(const RE::BGSKeyword* a_keyword)
		{
			static REL::Relocation<const RE::BGSKeyword**> supply{ SUPPLY_ACTION_KEYWORD };
			static REL::Relocation<const RE::BGSKeyword**> move{ MOVE_ACTION_KEYWORD };
			if (a_keyword == nullptr) {
				return SettlerTransfers::Action::kNone;
			}
			return a_keyword == *supply ? SettlerTransfers::Action::kSupplyLine : a_keyword == *move ? SettlerTransfers::Action::kMove : SettlerTransfers::Action::kNone;
		}

		// Off the main thread: whether the caravan menu's pick may go on to the engine at once, from the hooks' view alone
		// (SettlerTransfers::PassesNow): false keeps it for the main thread to decide (PostPick).
		bool PickPassesNow(const RE::TESObjectREFR& a_settler, const RE::BGSLocation* a_location, SettlerTransfers::Action a_action, std::uint32_t a_bench, bool a_listedFromHost)
		{
			SettlerTransfers::Picked picked;
			picked.action = a_action;
			picked.bench = a_bench;
			const auto location = a_location ? a_location->GetFormID() : 0;
			picked.destination = location != 0 && (location >> 24) != 0xFF;
			picked.editAllowed = EditAllowed();
			picked.listedFromHost = a_listedFromHost;
			std::optional<bool>                           runs;
			std::optional<SettlerRequests::HookView::Npc> settler;
			{
				std::scoped_lock l{ hookViewLock };
				picked.handsOver = hookView.HandsOver();
				runs = hookView.HostRuns(a_bench);
				settler = hookView.Settler(a_settler.GetFormID(), a_settler.As<RE::Actor>() != nullptr);
			}
			picked.hostRuns = runs.value_or(false);
			picked.settlerShared = settler && settler->shared;
			picked.settlerCopy = settler && settler->copy;
			picked.theirs = settler && settler->theirs;
			return SettlerTransfers::PassesNow(picked, runs.has_value(), settler.has_value());
		}

		// A pick kept from the engine off the main thread, decided there as PostGive decides a command: dropped if a load came
		// between, the settler changed or the location is no longer that form; dropped too when it was workshop mode's Supply
		// Line or Move at a settlement while the rule handed requests over and the host's game went since (unless the list was
		// the host's: PickTransfer refuses that with its own notice); else PickTransfer, and where that finds the game's own path
		// after all, the engine's event sent then, as the hook would have.
		void PostPick(const RE::NiPointer<RE::TESObjectREFR>& a_npc, RE::BGSLocation* a_location, RE::BGSKeyword* a_keyword, SettlerTransfers::Action a_action,
			std::uint32_t a_bench, bool a_listedFromHost, bool a_askable)
		{
			const auto npcId = a_npc->GetFormID();
			const auto npcBase = a_npc->GetObjectReference();
			const auto locationId = a_location ? a_location->GetFormID() : 0;
			const auto generation = loadGeneration.load();
			if (settlerPosted.fetch_add(1) < 4) {
				REX::INFO("WorkshopSync: our player's {} for {:08X} to {:08X} came off the main thread: decided there, at the next frame", Protocol::OpName(SettlerTransfers::OpOf(a_action)),
					npcId, locationId);
			}
			MainThread::Post([npc = a_npc, a_location, a_keyword, a_action, a_bench, a_listedFromHost, a_askable, npcId, npcBase, locationId, generation] {
				const auto op = Protocol::OpName(SettlerTransfers::OpOf(a_action));
				if (generation != loadGeneration.load() || !StillSame(npc.get(), npcId, npcBase, true) ||
					(a_location && RE::TESForm::GetFormByID(locationId) != a_location)) {
					++transfersNotAsked;
					if (settlerDropped.fetch_add(1) < 4) {
						REX::INFO("WorkshopSync: our player's {} for {:08X} to {:08X} dropped: a load came between, or the settler went, before the main thread ran it", op, npcId, locationId);
					}
					return;
				}
				if (a_askable && !a_listedFromHost && !HandsOver()) {
					++transfersNotAsked;
					settlerDropped.fetch_add(1);
					REX::INFO("WorkshopSync: our player's {} for {:08X} to {:08X} dropped: the host's game went before the main thread ran it", op, npcId, locationId);
					Hud::Notify(Text::Get("workshop.shared.transfer_host_away"));
					return;
				}
				if (PickTransfer(*npc, a_location, a_action, a_bench, a_listedFromHost)) {
					return;
				}
				if (++settlerLate <= 4) {
					REX::INFO("WorkshopSync: our player's {} for {:08X} to {:08X} is our game's own after all: its event sent to our scripts now", op, npcId, locationId);
				}
				originalTransferEvent(&npc, a_location, a_keyword);
			});
		}

		// The caravan menu's pick, in both games: at a settlement the host's game runs, kept from our game's event and asked of
		// the host's; for another player's NPC (any settlement menu: workshop mode's, a dialogue's, a scene's or a dismissed
		// companion's), kept from our game's event; everything else goes on as the game has it. On the main thread decided at
		// once; on any other (a menu's callback may come on the UI's thread, as workshop mode's Accept does) passed on at once
		// only where the view says it is the game's own, else kept and decided on the main thread (PostPick).
		void TransferEventHook(const RE::NiPointer<RE::TESObjectREFR>* a_npc, RE::BGSLocation* a_location, RE::BGSKeyword* a_keyword)
		{
			if (a_npc && *a_npc) {
				const auto action = ActionOfKeyword(a_keyword);
				// (a list from the host's settlements is one of workshop mode's: taken here, once, by its own pick)
				const bool listed = action != SettlerTransfers::Action::kNone && listedFromHost.exchange(false, std::memory_order_acq_rel);
				const auto bench = OpenBench();
				if (MainThread::IsMain()) {
					if (PickTransfer(**a_npc, a_location, action, bench, listed)) {
						return;
					}
				} else if (!PickPassesNow(**a_npc, a_location, action, bench, listed)) {
					bool askable = false;
					{
						std::scoped_lock l{ hookViewLock };
						askable = hookView.HandsOver() && bench != 0 && action != SettlerTransfers::Action::kNone;
					}
					PostPick(*a_npc, a_location, a_keyword, action, bench, listed, askable);
					return;
				}
			}
			originalTransferEvent(a_npc, a_location, a_keyword);
		}

		// The caravan menu's filter for one workshop of the engine's list: the value slot answers for the host while it runs.
		std::int32_t CaravanFilterHook(void* a_context, const void* a_handle)
		{
			if (hostRunsOpen.load(std::memory_order_acquire) != 0) {
				listedFromHost.store(true, std::memory_order_release);
			}
			inCaravanList = true;
			const auto result = originalCaravanFilter(a_context, a_handle);
			inCaravanList = false;
			return result;
		}

		// TESObjectREFR's GetActorValue (a reference that is no actor): inside the caravan menu's filter, at a settlement the
		// host's game runs, a workbench's workshopPlayerOwned is whether the host's player owns it, and 0 for the open workbench
		// (the settler's own: SettlerTransfers::Owned); anything else, the engine's.
		float RefGetValueHook(const RE::ActorValueOwner* a_this, const RE::ActorValueInfo& a_value)
		{
			const float engine = originalRefGetValue(a_this, a_value);
			const auto  open = hostRunsOpen.load(std::memory_order_acquire);
			if (!inCaravanList || open == 0) {
				return engine;
			}
			const auto values = RE::ActorValue::GetSingleton();
			if (!values || &a_value != values->workshopPlayerOwned) {
				return engine;
			}
			const auto ref = reinterpret_cast<const RE::TESObjectREFR*>(reinterpret_cast<std::uintptr_t>(a_this) - VALUE_OWNER_OFFSET);
			const auto id = ref->GetFormID();
			bool       owns = false;
			{
				std::scoped_lock l{ hostOwnedLock };
				owns = std::ranges::binary_search(hostOwned, id);
			}
			listedAnswers.fetch_add(1, std::memory_order_relaxed);
			return SettlerTransfers::Owned(engine, true, open, id, owns);
		}

		// Workshop mode's Supply Line asks for our player's Local Leader rank: at a settlement the host's game runs, the host's.
		std::uint8_t PerkRankHook(RE::Actor* a_actor, RE::BGSPerk* a_perk)
		{
			const auto engine = originalPerkRank(a_actor, a_perk);
			static REL::Relocation<RE::BGSPerk**> localLeader{ LOCAL_LEADER_PERK };
			const bool hostRuns = hostRunsOpen.load(std::memory_order_acquire) != 0 && a_perk != nullptr && a_perk == *localLeader;
			const int  rank = hostRank.load(std::memory_order_acquire);
			if (hostRuns) {
				perkAnswers.fetch_add(1, std::memory_order_relaxed);
			}
			return SettlerTransfers::PerkRank(engine, hostRuns, rank < 0 ? std::nullopt : std::optional<std::uint8_t>{ static_cast<std::uint8_t>(rank) });
		}

		// Supply lines and moves (SettlerTransfers.h): the three calls and the reference's value slot, each checked as 1.11.240
		// has it, all or none (the menus then list and offer what our own game has, as before).
		void InstallTransfers()
		{
			struct Site
			{
				std::uintptr_t at;
				std::uintptr_t target;
				const char*    what;
			};
			const std::array<Site, 3> sites{ {
				{ HookChain::Site(WORKSHOP_MENU.id(), WORKSHOP_MENU_PERK_CALL, GET_PERK_RANK.address()), GET_PERK_RANK.address(), "workshop mode's Supply Line asks for Local Leader" },
				{ HookChain::Site(CARAVAN_MENU_CALL.id(), CARAVAN_FILTER_CALL, CARAVAN_FILTER.address()), CARAVAN_FILTER.address(), "the caravan menu's list calls its filter" },
				{ HookChain::Site(CARAVAN_MENU_CALL.id(), CARAVAN_TRANSFER_CALL, SEND_TRANSFER_EVENT.address()), SEND_TRANSFER_EVENT.address(), "the caravan menu's pick sends the transfer event" },
			} };
			// Each the game's call or another plugin's hook of it (ours then goes in front of it and calls it).
			std::array<HookChain::Found, 3> found{};
			for (std::size_t i = 0; i < sites.size(); ++i) {
				const auto& site = sites[i];
				found[i] = HookChain::AtCall(site.at, site.target);
				if (!found[i].Chains()) {
					REX::WARN("WorkshopSync: {} ({:X}) isn't as 1.11.240 has it (another plugin's patch?); a friend's supply line or move at the host's settlement is not asked of the host",
						site.what, site.at);
					return;
				}
			}
			// The filter hands the value slot the workbench's ActorValueOwner (lea rcx,[rdi+58h]): what RefGetValueHook undoes.
			constexpr std::array<std::uint8_t, 4> OWNER_LEA{ 0x48, 0x8D, 0x4F, static_cast<std::uint8_t>(VALUE_OWNER_OFFSET) };
			if (std::memcmp(reinterpret_cast<const void*>(CARAVAN_FILTER.address() + CARAVAN_FILTER_OWNER_LEA), OWNER_LEA.data(), OWNER_LEA.size()) != 0) {
				REX::WARN("WorkshopSync: the caravan list's filter doesn't hand its workbench's value owner as 1.11.240 does; a friend's supply line or move at the host's settlement is not asked of the host");
				return;
			}
			const auto slot = REF_VALUE_VTABLE.address() + sizeof(void*) * GET_VALUE_SLOT;
			const auto current = *reinterpret_cast<const std::uintptr_t*>(slot);
			// The game's, or another plugin's hook of the slot. Ours calls it and changes only its answer.
			const auto value = HookChain::AtSlot(current, REF_GET_VALUE.address());
			if (!value.Chains()) {
				REX::WARN("WorkshopSync: a reference's GetActorValue (slot {} of {:X}) is {:X}, not 1.11.240's {:X}; a friend's supply line or move at the host's settlement is not asked of the host",
					GET_VALUE_SLOT, REF_VALUE_VTABLE.address(), current, REF_GET_VALUE.address());
				return;
			}
			auto& trampoline = REL::GetTrampoline();
			if (trampoline.free_size() < sites.size() * CALL_STUB) {
				REX::WARN("WorkshopSync: no room for the supply lines' hooks ({} bytes free); a friend's supply line or move at the host's settlement is not asked of the host",
					trampoline.free_size());
				return;
			}
			HookChain::Note(value, "WorkshopSync: a reference's GetActorValue");
			for (std::size_t i = 0; i < sites.size(); ++i) {
				HookChain::Note(found[i], std::format("WorkshopSync: {}", sites[i].what));
			}
			originalRefGetValue = reinterpret_cast<GetValueFn>(current);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&RefGetValueHook));
			originalPerkRank = reinterpret_cast<PerkRankFn>(trampoline.write_call<5>(sites[0].at, reinterpret_cast<void*>(&PerkRankHook)));
			originalCaravanFilter = reinterpret_cast<CaravanFilterFn>(trampoline.write_call<5>(sites[1].at, reinterpret_cast<void*>(&CaravanFilterHook)));
			originalTransferEvent = reinterpret_cast<TransferEventFn>(trampoline.write_call<5>(sites[2].at, reinterpret_cast<void*>(&TransferEventHook)));
			REX::INFO("WorkshopSync: the caravan menu hooked: at a settlement the host's game runs, it lists the host's settlements, Local Leader is the host's, and a supply line or move is asked of the host's game");
		}

		void TransferAnswered(std::uint32_t a_seq, std::uint8_t a_op, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending, std::uint32_t a_lacked)
		{
			const auto verdict = SettlerTransfers::Judge(a_why, SettlerTransfers::ActionOf(a_op));
			if (verdict.benchNotOwned) {
				NoteNotOwned(a_pending.bench);
			} else if (verdict.benchOwned) {
				NoteOwned(a_pending.bench);
			}
			++(a_why == Protocol::WorkshopAnswer::Why::kApplied ? transfersApplied : transfersRefused);
			REX::INFO("WorkshopSync: request {} ({}) for the settler {:08X} at workbench {:08X}: {}", a_seq, Protocol::OpName(a_op), a_pending.piece, a_pending.bench, Protocol::Name(a_why));
			NotifyAnswer(verdict.notice, a_why, a_lacked);
		}

		void SettlerAnswered(std::uint32_t a_seq, std::uint8_t a_op, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending, std::uint32_t a_lacked)
		{
			if (Protocol::WorkshopRequestOp::IsTransfer(a_op)) {
				TransferAnswered(a_seq, a_op, a_why, a_pending, a_lacked);
				return;
			}
			const auto verdict = SettlerRequests::Judge(a_why);
			if (verdict.benchNotOwned) {
				NoteNotOwned(a_pending.bench);
			} else if (verdict.benchOwned) {
				NoteOwned(a_pending.bench);
			}
			++(a_why == Protocol::WorkshopAnswer::Why::kApplied ? assignsApplied : assignsRefused);
			REX::INFO("WorkshopSync: request {} (assign) for the settler {:08X} at workbench {:08X}: {}", a_seq, a_pending.piece, a_pending.bench, Protocol::Name(a_why));
			NotifyAnswer(verdict.notice, a_why, a_lacked);
		}

		// ---- The host's side ----

		void AnswerSettler(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why)
		{
			const bool applied = a_why == Protocol::WorkshopAnswer::Why::kApplied;
			if (Protocol::WorkshopRequestOp::IsTransfer(a_request.op)) {
				++(applied ? transfersServed : transfersTurnedDown);
			} else {
				++(applied ? assignsServed : assignsTurnedDown);
			}
			REX::INFO("WorkshopSync: player {}'s request {} ({}) at workbench {:08X}, the settler {:08X} to {:08X}: {}", a_request.playerId, a_request.seq,
				Protocol::OpName(a_request.op), a_request.workshop, a_request.settler, a_request.target, Protocol::Name(a_why));
			PushShared(Protocol::Encode(Protocol::WorkshopAnswer{ a_request.seq, a_request.playerId, a_request.op, a_why, a_request.workshop, applied ? a_request.target : 0 },
				Protocol::MessageType::kReportWorkshopAnswer));
		}

		// A bed, or something a settler works at: all the workshop's script assigns (WorkshopObjectScript.IsBed, RequiresActor).
		bool TakesSettler(const RE::TESObjectREFR& a_piece)
		{
			const auto keyword = RE::TESForm::GetFormByID<RE::BGSKeyword>(WORK_OBJECT_KEYWORD);
			if (keyword && static_cast<const RE::IKeywordFormBase&>(a_piece).HasKeyword(keyword)) {
				return true;
			}
			const auto values = RE::ActorValue::GetSingleton();
			const auto beds = values ? values->resourceBed : nullptr;
			return beds && a_piece.GetBaseActorValue(*beds) > 0.0f;
		}

		// What the workshop's object script says of a piece (WorkshopObjectScript, or a script extending it, as a turret's
		// workshopObjectActorScript): bound at all, registered with a workbench (workshopID, -1 until the script's
		// AssignObjectToWorkshop), and open to the player's command (bAllowPlayerAssignment, which the data turns off on a
		// few pieces). Read on the main thread, as the game's own command reads them.
		struct PieceScript
		{
			bool scripted = false;
			bool registered = false;
			bool playerAssignable = false;
		};

		PieceScript ReadPieceScript(RE::TESObjectREFR& a_piece)
		{
			PieceScript said;
			const auto object = Papyrus::BoundObject(&a_piece, "WorkshopObjectScript", false, false);
			if (!object) {
				return said;
			}
			said.scripted = true;
			const auto id = object->GetProperty(RE::BSFixedString{ "workshopID" });
			said.registered = id && id->is<std::int32_t>() && RE::BSScript::get<std::int32_t>(*id) > -1;
			const auto allowed = object->GetProperty(RE::BSFixedString{ "bAllowPlayerAssignment" });
			said.playerAssignable = allowed && allowed->is<bool>() && RE::BSScript::get<bool>(*allowed);
			return said;
		}

		// A friend's supply line or move for one of our settlers (kSupplyLine, kTransfer). What our game finds of it decides
		// (SettlerTransfers::Refusal); then our game sends the engine's own event for it, as our caravan menu's pick would, and
		// the settler's workshop script does the rest in our save. The main thread.
		void ServeTransfer(const Protocol::WorkshopRequest& a_request)
		{
			const auto action = SettlerTransfers::ActionOf(a_request.op);
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			const auto localId = NpcSync::LocalRef(a_request.settler);
			const auto settlerRef = localId != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(localId) : nullptr;
			const auto actor = settlerRef ? settlerRef->As<RE::Actor>() : nullptr;
			const auto location = RE::TESForm::GetFormByID<RE::BGSLocation>(a_request.target);
			SettlerTransfers::Facts facts;
			facts.action = action;
			facts.benchKnown = IsWorkbenchAnchor(bench);
			facts.hostOwned = facts.benchKnown && HostsBench(bench);
			facts.editAllowed = EditAllowed();
			facts.settlerKnown = actor && actor != RE::PlayerCharacter::GetSingleton() && !Puppets::IsPuppet(actor) && !actor->IsDead(false) && !actor->IsDeleted() && !actor->IsDisabled();
			facts.settlerOfBench = facts.settlerKnown && bench && BenchOf(*actor) == bench;
			// What our own workshop mode would offer that on: the engine's keyword on the live actor (our game names no actor
			// for the keyword hook's yes: that is a friend's game's).
			const auto keyword = action == SettlerTransfers::Action::kSupplyLine ? CaravanKeyword() : MoveKeyword();
			facts.offered = facts.settlerOfBench && keyword && static_cast<const RE::IKeywordFormBase&>(*actor).HasKeyword(keyword);
			if (facts.settlerKnown) {
				const auto companions = RE::TESForm::GetFormByID<RE::TESFaction>(COMPANION_FACTION);
				facts.companion = companions && actor->IsInFaction(companions);
			}
			const auto destination = BenchAt(location);
			facts.destinationKnown = static_cast<bool>(destination);
			facts.destinationOwned = destination && HostsBench(destination.get());
			facts.destinationOther = destination && bench && destination.get() != bench;
			// What our own caravan menu would list from there (the filter's tests workshop mode turns on: see the constants).
			static REL::Relocation<RE::BGSKeyword**> match{ CARAVAN_MATCH_KEYWORD };
			const auto carries = [](const RE::TESObjectREFR* a_ref) { return *match && static_cast<const RE::IKeywordFormBase&>(*a_ref).HasKeyword(*match); };
			facts.destinationFits = facts.destinationOther && carries(destination.get()) == carries(bench);
			facts.localLeader = action != SettlerTransfers::Action::kSupplyLine || OurLocalLeader() > 0;
			if (action == SettlerTransfers::Action::kSupplyLine && facts.destinationOther) {
				static REL::Relocation<RE::BGSKeyword**> link{ CARAVAN_LINK_KEYWORD };
				static REL::Relocation<bool (*)(RE::BGSLocation*, RE::BGSLocation*, RE::BGSKeyword*)> linked{ ARE_LOCATIONS_LINKED };
				const auto from = SettlementOf(bench);
				// Unknown (no settlement location, no keyword): taken as linked, so nothing is made that our menu wouldn't.
				facts.routeLinked = !from || !location || !*link || linked(from, location, *link) || linked(location, from, *link);
			}
			if (facts.benchKnown) {
				Protocol::WorkshopItem spot;
				spot.workshop = a_request.workshop;
				spot.position[0] = bench->data.location.x;
				spot.position[1] = bench->data.location.y;
				spot.position[2] = bench->data.location.z;
				EngineWorld world;
				facts.benchLoaded = world.Loaded(spot) && actor && actor->Get3D();
			}
			if (const auto why = SettlerTransfers::Refusal(facts)) {
				AnswerSettler(a_request, *why);
				return;
			}
			static REL::Relocation<RE::BGSKeyword**> supply{ SUPPLY_ACTION_KEYWORD };
			static REL::Relocation<RE::BGSKeyword**> move{ MOVE_ACTION_KEYWORD };
			const auto actionKeyword = action == SettlerTransfers::Action::kSupplyLine ? *supply : *move;
			if (!actionKeyword) {
				AnswerSettler(a_request, Protocol::WorkshopAnswer::Why::kFailed);
				return;
			}
			static REL::Relocation<TransferEventFn> send{ SEND_TRANSFER_EVENT };
			const RE::NiPointer<RE::TESObjectREFR> npc{ actor };
			send(&npc, location, actionKeyword);
			NpcSync::OnLocalInteraction(a_request.settler);
			AnswerSettler(a_request, Protocol::WorkshopAnswer::Why::kApplied);
		}

		// A friend's job for one of our settlers (kAssign). What our game finds of it decides (SettlerRequests::Refusal); then
		// the workshop's own script gives the settler the job, as our player's command would, and our game runs the settler
		// (taken over as one our player talked to is) so it walks to the job here. The script reports nothing back: the answer
		// says the job was given once every fact held. The main thread (the session's messages).
		void ServeSettler(const Protocol::WorkshopRequest& a_request)
		{
			MainThread::Assert("WorkshopSync::ServeSettler");
			if (!Protocol::WorkshopRequestOp::IsSettler(a_request.op)) {
				AnswerSettler(a_request, Protocol::WorkshopAnswer::Why::kFailed);
				return;
			}
			// A few a second per friend (each runs a workshop script); past them refused without a look, logged the first times.
			if (!servePace.Take(a_request.playerId, Clock::now())) {
				if (++assignsPaced <= 5) {
					REX::WARN("WorkshopSync: player {}'s settler requests come faster than {} a second; request {} refused", a_request.playerId, SettlerRequests::SERVE_PER_SECOND,
						a_request.seq);
				}
				++(Protocol::WorkshopRequestOp::IsTransfer(a_request.op) ? transfersTurnedDown : assignsTurnedDown);
				PushShared(Protocol::Encode(Protocol::WorkshopAnswer{ a_request.seq, a_request.playerId, a_request.op, Protocol::WorkshopAnswer::Why::kFailed, a_request.workshop, 0 },
					Protocol::MessageType::kReportWorkshopAnswer));
				return;
			}
			if (Protocol::WorkshopRequestOp::IsTransfer(a_request.op)) {
				ServeTransfer(a_request);
				return;
			}
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			const auto localId = NpcSync::LocalRef(a_request.settler);
			const auto settlerRef = localId != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(localId) : nullptr;
			const auto actor = settlerRef ? settlerRef->As<RE::Actor>() : nullptr;
			const auto piece = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
			SettlerRequests::Facts facts;
			facts.benchKnown = IsWorkbenchAnchor(bench);
			facts.hostOwned = facts.benchKnown && HostsBench(bench);
			facts.editAllowed = EditAllowed();
			facts.settlerKnown = actor && actor != RE::PlayerCharacter::GetSingleton() && !Puppets::IsPuppet(actor) && !actor->IsDead(false) && !actor->IsDeleted() && !actor->IsDisabled();
			facts.settlerOfBench = facts.settlerKnown && bench && BenchOf(*actor) == bench;
			// What our own workshop mode would offer Command on (the roster's test, OurSettlers): a turret, a brahmin or anything
			// else the workshop links there carries no command keyword, and the workshop's script is never run on it.
			const auto keyword = CommandKeyword();
			facts.commandable = facts.settlerOfBench && keyword && static_cast<const RE::IKeywordFormBase&>(*actor).HasKeyword(keyword);
			if (facts.settlerKnown) {
				const auto companions = RE::TESForm::GetFormByID<RE::TESFaction>(COMPANION_FACTION);
				facts.companion = companions && actor->IsInFaction(companions);
			}
			facts.pieceKnown = piece && !piece->IsDeleted() && !piece->IsDisabled();
			// One of this workbench's own pieces: linked to it, not our copy of a friend's piece (its builder's game's), not the
			// workbench, and no actor (a settler is linked to the bench like a piece).
			facts.pieceOfBench = facts.pieceKnown && bench && piece != bench && BenchOf(*piece) == bench && !IsCopy(piece) && !IsWorkbenchAnchor(piece) && !piece->As<RE::Actor>();
			facts.assignable = facts.pieceOfBench && TakesSettler(*piece);
			if (facts.assignable) {
				// What the game's own command reads of the piece's script before it assigns (WorkshopObjectScript.
				// ActivatedByWorkshopActor, WorkshopParentScript.AssignActorToObject).
				const auto script = ReadPieceScript(*piece);
				facts.scripted = script.scripted;
				facts.registered = script.registered;
				facts.playerAssignable = script.playerAssignable;
			}
			Protocol::WorkshopItem spot;
			spot.workshop = a_request.workshop;
			if (const auto at = facts.pieceKnown ? piece : bench) {
				spot.position[0] = at->data.location.x;
				spot.position[1] = at->data.location.y;
				spot.position[2] = at->data.location.z;
			}
			EngineWorld world;
			facts.benchLoaded = facts.benchKnown && world.Loaded(spot);
			if (const auto why = SettlerRequests::Refusal(facts)) {
				AnswerSettler(a_request, *why);
				return;
			}
			Trace::Mark(Trace::MarkId::kWsServe, piece->GetFormID(), a_request.op);  // the job queued for the console's walk
			ConsoleQueue::Run(SettlerRequests::AssignCommand(actor->GetFormID(), piece->GetFormID()));
			// The rest of the game's own command (WorkshopObjectScript.ActivatedByWorkshopActor): the settler's "just assigned"
			// state (WorkshopNPCScript.StartAssignmentTimer: the WorkshopActorAssigned value, its timer, the package looked at
			// again, which the script's assignment does only for a work object, not a bed). Its own call, so it may run before the
			// console's assignment (which waits for the workshop's edit lock): nothing in it reads the assignment, and the AI looks at
			// the settler's packages again on its own (at once for a work object, whose assignment asks for it). Not the command's message or the settler's line: those
			// are our player's, and the friend has the answer's notice.
			Papyrus::CallMethod(actor, "WorkshopNPCScript", "StartAssignmentTimer", false, true);
			NpcSync::OnLocalInteraction(a_request.settler);
			AnswerSettler(a_request, Protocol::WorkshopAnswer::Why::kApplied);
		}
	}

	RE::NiPointer<RE::TESObjectREFR> BenchOfSettler(const RE::Actor& a_actor, std::uint32_t a_sessionId)
	{
		for (const auto bench : { BenchOf(a_actor), SaveGuard::LookUp<RE::TESObjectREFR>(roster.BenchOf(a_sessionId)) }) {
			if (bench && IsWorkbenchAnchor(bench)) {
				return RE::NiPointer<RE::TESObjectREFR>{ bench };
			}
		}
		return BenchAt(SettlementOf(&a_actor));
	}

	void InstallSettlers()
	{
		if (originalGiveCommand) {
			return;
		}
		InstallSettlersAway();  // our own runtime settlers at the host's settlements put away (PutAway::Settlers)
		const auto where = HookChain::Site(GIVE_COMMAND.id(), GIVE_COMMAND_EVENT_CALL, SEND_GIVE_COMMAND.address());
		if (!HookChain::Note(HookChain::AtCall(where, SEND_GIVE_COMMAND.address()), "WorkshopSync: command mode's give-command event")) {
			REX::WARN("WorkshopSync: the give-command's event ({:X}+{:X}) doesn't call what 1.11.240 calls there (another plugin's patch?); not patched, so a friend's job for one of the host's settlers is not asked of the host",
				GIVE_COMMAND.address(), GIVE_COMMAND_EVENT_CALL);
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the settlers' hook ({} bytes free); a friend's job for one of the host's settlers is not asked of the host", trampoline.free_size());
			return;
		}
		originalGiveCommand = reinterpret_cast<GiveCommandFn>(trampoline.write_call<5>(where, reinterpret_cast<void*>(&GiveCommandHook)));
		REX::INFO("WorkshopSync: command mode's give-command hooked: at a settlement the host owns, a friend's job for a settler is asked of the host's game, which assigns it");
		InstallTransfers();  // supply lines and moves (SettlerTransfers.h): they need the settlement known as the host's, as jobs do
		// Command offered on the host's settlers (SettlerRoster.h): Actor's HasKeyword slot, as 1.11.240 has it (TESObjectREFR's
		// thunk, which takes the reference 0x50 before the keyword base), or not patched: Command is then offered on our own
		// save's settlers alone, as before.
		const auto                  slot = ACTOR_KEYWORD_VTABLE.address() + sizeof(void*) * HAS_KEYWORD_SLOT;
		const auto                  current = *reinterpret_cast<const std::uintptr_t*>(slot);
		std::array<std::uint8_t, 4> adjust{};
		std::memcpy(adjust.data(), reinterpret_cast<const void*>(REF_HAS_KEYWORD.address() + REF_HAS_KEYWORD_ADJUST), adjust.size());
		// The slot may hold another plugin's hook instead of the game's thunk (ours then calls it). The offset the hook takes off
		// is the thunk's own, read from the game's code either way.
		const auto found = HookChain::AtSlot(current, REF_HAS_KEYWORD.address());
		if (!found.Chains() || adjust != std::array<std::uint8_t, 4>{ 0x48, 0x83, 0xC1, 0xB0 }) {
			REX::WARN("WorkshopSync: Actor's HasKeyword (slot {} of {:X}) is {:X}, not 1.11.240's {:X} as read (another plugin's hook?); Command is offered on our own save's settlers alone",
				HAS_KEYWORD_SLOT, ACTOR_KEYWORD_VTABLE.address(), current, REF_HAS_KEYWORD.address());
			return;
		}
		HookChain::Note(found, "WorkshopSync: Actor's HasKeyword");
		originalActorHasKeyword = reinterpret_cast<HasKeywordFn>(current);
		REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&ActorHasKeywordHook));
		REX::INFO("WorkshopSync: Actor's HasKeyword hooked (slot {} of {:X}): in workshop mode at a settlement the host's game runs, Command is offered on the settlers its game named there",
			HAS_KEYWORD_SLOT, ACTOR_KEYWORD_VTABLE.address());
	}

	void InstallTaken()
	{
		if (originalActorOwner) {
			return;
		}
		const auto where = HookChain::Site(CARD.id(), CARD_OWNER_CALL, ACTOR_OWNER.address());
		const auto found = HookChain::AtCall(where, ACTOR_OWNER.address());
		if (!HookChain::Note(found, "WorkshopSync: the workshop card's question of an owner")) {
			REX::WARN("WorkshopSync: the workshop card doesn't ask for a piece's owner where 1.11.240 does (another plugin's patch?); not patched, so the host's stores, crops and beds look unoccupied to a friend");
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the workshop card's hook ({} bytes free); the host's stores, crops and beds look unoccupied to a friend", trampoline.free_size());
			return;
		}
		originalActorOwner = reinterpret_cast<ActorOwnerFn>(found.target);  // first: the card may be drawn as the call is written
		trampoline.write_call<5>(where, reinterpret_cast<void*>(&CardOwnerHook));
		REX::INFO("WorkshopSync: the workshop card's question of an owner hooked: the host's pieces that have a settler aren't shown as unoccupied");
	}

	void InstallJobs()
	{
		const auto where = HookChain::Site(CARD.id(), CARD_JOB_CALL, SETTLER_JOB.address());
		const auto found = HookChain::AtCall(where, SETTLER_JOB.address());
		auto&      trampoline = REL::GetTrampoline();
		if (!originalSettlerJob) {
			if (!HookChain::Note(found, "WorkshopSync: the workshop card's question of a settler's job") || trampoline.free_size() < CALL_STUB) {
				REX::WARN("WorkshopSync: the workshop card doesn't ask for a settler's job where 1.11.240 does (another plugin's patch?), or there is no room for the hook; the host's settlers read as unassigned to a friend");
			} else {
				originalSettlerJob = reinterpret_cast<SettlerJobFn>(found.target);  // first: the card may be drawn as the call is written
				trampoline.write_call<5>(where, reinterpret_cast<void*>(&CardJobHook));
			}
		}
		if (!originalInFaction) {
			const auto function = RE::SCRIPT_FUNCTION::LocateScriptCommand("GetInFaction");
			if (!function || !function->conditionFunction) {
				REX::WARN("WorkshopSync: the game's GetInFaction condition wasn't found; an NPC the host recruited can still ask a friend to be taken in");
				return;
			}
			const auto slot = reinterpret_cast<std::uintptr_t>(std::addressof(function->conditionFunction));
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), IN_FACTION_CONDITION.address()), "WorkshopSync: the GetInFaction condition");
			originalInFaction = function->conditionFunction;  // set before the patch, so the hook never finds none
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&InFactionHook));
		}
	}

	void OnSettlerJobs(const Protocol::SettlerJobs& a_list)
	{
		MainThread::Assert("WorkshopSync::OnSettlerJobs");
		if (hostsJobs.Take(a_list)) {
			nextJobsLook = {};
			ShowRecruited();
			REX::INFO("WorkshopSync: the host's settlers and their jobs at workbench {:08X}: {}", a_list.bench, a_list.settlers.size());
		}
	}

	void OnTakenPieces(const Protocol::TakenPieces& a_list)
	{
		MainThread::Assert("WorkshopSync::OnTakenPieces");
		if (hostsTaken.Take(a_list)) {
			nextTakenLook = {};
			REX::INFO("WorkshopSync: the host's pieces with a settler at workbench {:08X}: {}", a_list.bench, a_list.pieces.size());
		}
	}

	void OnSettlers(const Protocol::BenchSettlers& a_list)
	{
		MainThread::Assert("WorkshopSync::OnSettlers");
		++rosterTaken;
		if (roster.Take(a_list)) {
			nextOffer = {};  // offered again at the next frame
			REX::INFO("WorkshopSync: the host's settlers at workbench {:08X}: {} ({} settlements named)", a_list.bench, a_list.settlers.size(), roster.Benches());
		}
	}

	void OnBuildRight(bool a_mayBuild)
	{
		MainThread::Assert("WorkshopSync::OnBuildRight");
		if (mayBuild.exchange(a_mayBuild) != a_mayBuild) {
			REX::INFO("WorkshopSync: our player {} build at the host's settlements", a_mayBuild ? "may" : "may not");
		}
	}

	void OnHostSettlements(const Protocol::HostSettlements& a_told)
	{
		MainThread::Assert("WorkshopSync::OnHostSettlements");
		const auto before = hostSettlements.Owned();
		if (hostSettlements.Take(a_told)) {
			PublishHostSettlements();
			for (const auto bench : hostSettlements.Owned()) {
				if (!std::ranges::binary_search(before, bench)) {
					taught.Forget(bench);  // an answer from before it was the host's
					std::scoped_lock l{ copyIdsLock };
					notOwnedBenches.erase(bench);
				}
			}
			REX::INFO("WorkshopSync: the host's settlements: {} (Local Leader {})", hostSettlements.Owned().size(), hostSettlements.LocalLeader().value_or(0));
		}
	}

	void OnSettlementRunners(const Protocol::SettlementRunners& a_told)
	{
		MainThread::Assert("WorkshopSync::OnSettlementRunners");
		std::vector<std::uint32_t> changed;
		{
			std::scoped_lock l{ runnersLock };
			changed = runners.Take(a_told);
		}
		if (changed.empty()) {
			return;
		}
		for (const auto bench : changed) {
			WorkshopCleared::OnRunner(bench);
			const auto runner = RunnerOf(bench);
			REX::INFO("WorkshopSync: the settlement of workbench {:08X} is run by {}", bench, runner == 0 ? "nobody but the host" : runner == ourId ? "our game" : "a friend's game");
			const auto walked = builtWalk.ForgetAt(bench);
			if (SharesBuiltAt(bench)) {
				continue;  // told anew as the cells are looked over again, those built in the session too
			}
			// Out of the session by the server's word (WorkshopStore::TakeOut), those built in it too: not compared, and no pieces
			// of the others'. Reports of ours the comparison hasn't heard of yet are the same pieces'.
			{
				std::scoped_lock r{ reportedLock };
				std::erase_if(compareInbox, [&](const auto& a_entry) { return a_entry.first.workshop == bench; });
			}
			compare.ForgetAt(bench);
			for (const auto ref : walked) {
				compare.Forget(ref);
			}
			std::scoped_lock l{ actorPiecesLock };
			std::erase_if(actorPieces, [&](const auto& a_entry) { return a_entry.second == bench; });
		}
		lookAgain = true;
		nextCellLook = {};
		nextPutAway = {};
	}

	bool HostRunsSettlement(std::uint32_t a_bench)
	{
		MainThread::Assert("WorkshopSync::HostRunsSettlement");
		if (a_bench == 0 || !originalGiveCommand || !HandsOver()) {
			return false;  // without the hook nothing could be asked: the settlers are run as before the rule
		}
		// One of the host's pieces standing there as our copy, or the host's game naming its settlers there (SettlerRoster.h:
		// its game names those of settlements it owns, and the server takes the names from it alone).
		return SettlerRequests::HostRuns(true, taught.IsNotOwned(a_bench), taught.IsOwned(a_bench), HostsCopyAt(a_bench) || roster.Any(a_bench), RunnerOf(a_bench) != 0);
	}

	bool AwaitsPutAway(RE::Actor& a_actor)
	{
		if (!Protocol::IsSpawnRef(a_actor.GetFormID()) || !settlersAwayReady) {
			return false;
		}
		const auto bench = BenchOf(a_actor);
		return bench && PutsAwayAt(bench->GetFormID()) && WatchScriptDisables() && PutAway::SettlerAwaits(SettlerAwayFacts(a_actor, bench->GetFormID()));
	}

	std::uint32_t SettlerBenchToShare(RE::Actor& a_actor)
	{
		if (!Serves() && !RunsAny()) {
			return 0;
		}
		const auto bench = BenchOf(a_actor);
		if (!bench) {
			return 0;
		}
		auto facts = SettlerSpawns::FactsAt(bench->GetFormID(), IsWorkbenchAnchor(bench), RunnerOf(bench->GetFormID()), ourId, OwnBench(bench), Serves());
		facts.alive = !a_actor.IsDead(false);
		facts.companion = NpcSync::IsOurCompanion(&a_actor);
		// What our own workshop mode offers Command on, as the engine answers it for the live actor (the roster's test,
		// OurSettlers): a turret, whatever its base record (a templated one carries neither keyword there), or a brahmin has
		// no command keyword. The settlement's animals are shared all the same, and offered Command by nobody.
		const auto keyword = CommandKeyword();
		facts.commandable = keyword && static_cast<const RE::IKeywordFormBase&>(a_actor).HasKeyword(keyword);
		facts.animal = !facts.commandable && IsSettlementAnimal(a_actor);
		// A robot (Automatron's, built at the robot workbench): commandable, but a built piece. Its live race says so (a
		// templated record's own race need not).
		const auto race = a_actor.race;
		facts.built = (race && static_cast<const RE::BGSKeywordForm*>(race)->HasKeywordString("ActorTypeRobot")) || IsRackBase(a_actor.GetObjectReference());
		return SettlerSpawns::BenchToName(facts);
	}

	std::string DescribeSettlers()
	{
		// Every field's name is this line's own: the dev command prints it after DescribeShared's, and the rig reads a field by
		// its name. assignCommanded is the actor in our player's command mode (PlayerCharacter's own handle), 0 when none.
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto commanded = player ? player->actorDoingPlayerCommand.get() : nullptr;
		// offerHook: Actor's HasKeyword slot hooked; rosterBenches: the host's settlements whose settlers we heard;
		// rosterHere: of the one workshop mode is open at; offered: those offered Command now (offeredIds: the first eight,
		// our game's form ids); offeredYes: the engine's questions answered yes for them; rosterSent/rosterReports: the host's
		// game's settlements told, and the lists sent. settlerPosted: jobs and caravan picks the hooks kept from the engine off
		// the main thread and handed to it; settlerDropped: of those, dropped there (a load, a reference gone, the host gone);
		// settlerLate: of those, our game's own after all (the engine's event sent then); theirsKept: our settlement menus' picks
		// (workshop mode's, a dialogue's, a scene's) for another player's NPC, kept from our scripts with a notice.
		std::string ids;
		for (std::size_t i = 0; i < offeredHere.size() && i < 8; ++i) {
			ids += std::format("{}{:08X}", i ? "," : "", offeredHere[i]);
		}
		// takenHere: the host's pieces with a settler at the open settlement, found here; takenYes: the card's questions answered for them.
		const auto here = [] {
			std::scoped_lock l{ takenLock };
			return takenHere.size();
		}();
		// jobsHere: the host's settlers of the open settlement, found here; jobsYes: the card's questions answered with the host's
		// word; recruited: the host's recruits a condition is answered for, recruitedYes: how often.
		const auto [jobs, recruited] = [] {
			std::scoped_lock l{ jobsLock };
			return std::pair{ jobsHere.size(), recruitedHere.size() };
		}();
		return std::format("settlers: assignHook={} assignOpen={:08X} assignHostRuns={} assignCommanded={:08X} assignsAsked={} assignsNotAsked={} assignsApplied={} assignsRefused={} assignsServed={} assignsTurnedDown={} assignsPaced={} offerHook={} rosterBenches={} rosterHere={} rosterTaken={} offered={} offeredIds={} offeredYes={} rosterSent={} rosterReports={} transferHooks={} transfersAsked={} transfersNotAsked={} transfersApplied={} transfersRefused={} transfersServed={} transfersTurnedDown={} hostSettlements={} hostLeader={} hostRunsOpen={:08X} listedAnswers={} perkAnswers={} settlementsTold={} settlementsReports={} settlerPosted={} settlerDropped={} settlerLate={} theirsKept={} takenHook={} takenBenches={} takenHere={} takenYes={} takenSent={} jobHook={} jobBenches={} jobsHere={} jobsYes={} jobsSent={} recruitHook={} recruited={} recruitedYes={}",
			originalGiveCommand != nullptr, OpenBench(), OpenBench() != 0 && HostRunsSettlement(OpenBench()), commanded ? commanded->GetFormID() : 0, assignsAsked, assignsNotAsked, assignsApplied,
			assignsRefused, assignsServed, assignsTurnedDown, assignsPaced, originalActorHasKeyword != nullptr, roster.Benches(), roster.Of(OpenBench()).size(), rosterTaken, offeredHere.size(),
			ids.empty() ? std::string{ "none" } : ids, offeredYes.load(), rosterSent.Benches(), rosterSent.Reports(), originalTransferEvent != nullptr, transfersAsked, transfersNotAsked,
			transfersApplied, transfersRefused, transfersServed, transfersTurnedDown, hostSettlements.Owned().size(), hostRank.load(), hostRunsOpen.load(), listedAnswers.load(),
			perkAnswers.load(), settlementsSent.Told(), settlementsSent.Reports(), settlerPosted.load(), settlerDropped.load(), settlerLate, theirsKept, originalActorOwner != nullptr, hostsTaken.Benches(), here, takenYes.load(), takenSent.Benches(),
			originalSettlerJob != nullptr, hostsJobs.Benches(), jobs, jobsYes.load(), jobsSent.Benches(), originalInFaction != nullptr, recruited, recruitedYes.load());
	}

	void OnWelcome(std::uint32_t a_hostId, std::uint32_t a_ourId, bool a_sameSession)
	{
		ourId = a_ourId;
		const auto now = Clock::now();
		const bool tooLong = lostAt && now - *lostAt >= WorkshopResend::LONGEST_AWAY;
		if (!a_sameSession || tooLong) {
			// What the link failure kept is another session's, or our player has been playing alone since.
			if (const auto gone = requests.ForgetChecked(); gone > 0) {
				REX::INFO("WorkshopSync: {} requests are not asked again: {}", gone, tooLong ? "the link was down too long" : "the session is another");
			}
			std::scoped_lock l{ outLock };
			resends.Clear();
		}
		if (!a_sameSession) {
			sessionWords.Clear();
			ForgetWaiting();
			std::scoped_lock l{ runnersLock };
			runners.Clear();
		}
		ownSent.Forget();  // the server forgot what our player owns as we left; whose settlement each is it says after the welcome
		nextOwnRound = {};
		lostAt.reset();
		sessionWords.Again();
		catchUp.Welcomed(now);
		{
			std::scoped_lock l{ outLock };
			inSession = true;
		}
		claimInputAt.store(Clock::now().time_since_epoch().count());  // the session's building comes now (SavedCopies::SessionMayClaim)
		hostId.store(a_hostId);
		mayBuild.store(BuildRules::AtWelcome(HostRules::Get().whoBuilds, a_hostId, a_ourId));  // the server's own word follows (OnBuildRight)
		hostGone = false;
		resendDue = true;  // what a link failure kept open is asked again at the next frame (ResendAfterFailure)
		// The server's table of the host's settlement figures may be another session's: the host's game tells them all again,
		// and a friend's game hears them again after this.
		numbersReporter.Forget();
		{
			std::scoped_lock n{ numbersLock };
			numbersHeard.Clear();
		}
		roster.Clear();       // the server sends the host's settlers again after the welcome
		rosterSent.Forget();  // ...and the host's game tells them again
		hostsTaken.Clear();        // ...and which pieces have a settler
		takenSent.Forget();
		nextTakenRound = {};
		nextRosterRound = {};
		hostSettlements.Clear();     // ...and the host's settlements
		PublishHostSettlements();
		settlementsSent.Forget();
		nextSettlementsRound = {};
		if (a_hostId == 0) {
			REX::INFO("WorkshopSync: no host's game in the session (a dedicated server): the shared workshop asks nothing");
		}
	}

	std::string ScrapForDev(RE::TESObjectREFR* a_ref, bool a_engine)
	{
		if (!a_ref || a_ref->IsDeleted()) {
			return "error: no such reference, or deleted already";
		}
		if (Blocked(*a_ref) && AdmitsCopy(*a_ref)) {
			// Our copy of the host's piece (the friend's side): its scrap asked of the host, as the confirmation's Yes (or, for a wire, the key) asks it.
			AskScrap(*a_ref);
			return std::format("copy {:08X}: its scrap asked of the host (nothing scrapped here)", a_ref->GetFormID());
		}
		if (IsCopy(a_ref)) {
			return "error: a copy of a friend's piece: its builder's game scraps it";
		}
		const auto bench = BenchOf(*a_ref);
		const auto id = a_ref->GetFormID();
		if (!bench) {
			// Runtime ids are each game's own: on another machine the same id names something else (an NPC, a stand-in, a
			// dropped item), which must not be reported scrapped and deleted. Only a piece linked to a workbench is a piece.
			REX::INFO("WorkshopSync: wsscrap {:08X} refused: not a workshop piece linked to a workbench", id);
			return std::format("error: {:08X} is no workshop piece linked to a workbench: not scrapped", id);
		}
		if (a_engine) {
			// The engine's own scrap, as a friend's request runs it (the yield into the workbench): the request path's probe.
			if (Held(*a_ref)) {
				return std::format("error: {:08X} is held in workshop mode: put it down first", id);
			}
			const auto steps = ScrapPiece(*a_ref, *bench);
			return std::format("scrapped {:08X} (workbench {:08X}) with the engine's scrap: {} | disabled={} deleted={}", id, bench->GetFormID(), steps, a_ref->IsDisabled(), a_ref->IsDeleted());
		}
		// What the engine's scrap does, short of the yield: told to the workbench's scripts, off the grids and the links,
		// out of the budget, unlinked, reported scrapped for the friends' copies, disabled and deleted.
		NotifyDestroyed(bench, *a_ref);
		Unbuild(*a_ref, bench, true);
		ReportRef(a_ref, bench, Protocol::WorkshopOp::kScrapped);
		Bury(*a_ref);
		gridNamedFrame = ~0ull;
		return std::format("scrapped {:08X} (workbench {:08X}): off the grids, the budget and the workbench, reported, deleted", id, bench ? bench->GetFormID() : 0);
	}

	std::string StoreForDev(RE::TESObjectREFR* a_ref)
	{
		if (!a_ref || a_ref->IsDeleted() || a_ref->IsDisabled()) {
			return "error: no such reference, or deleted or disabled already";
		}
		if (Blocked(*a_ref) && AdmitsCopy(*a_ref)) {
			AskStore(*a_ref);
			return std::format("copy {:08X}: its store asked of the host (nothing stored here)", a_ref->GetFormID());
		}
		if (IsCopy(a_ref) || Blocked(*a_ref)) {
			return "error: a copy of a friend's piece: its builder's game stores it";
		}
		const auto bench = BenchOf(*a_ref);
		const auto id = a_ref->GetFormID();
		if (!bench) {
			return std::format("error: {:08X} is no workshop piece linked to a workbench: not stored", id);
		}
		if (!a_ref->Get3D()) {
			return std::format("error: {:08X} has no 3D yet", id);
		}
		if (Held(*a_ref)) {
			return std::format("error: {:08X} is held in workshop mode: put it down first", id);
		}
		if (NoTurretActor(*a_ref) || !EngineCanStore(*a_ref)) {
			return std::format("error: the engine's own store test refuses {:08X} (an actor, a pre-placed piece, a wire)", id);
		}
		const auto base = a_ref->GetObjectReference();
		const auto baseId = base ? base->GetFormID() : 0;
		const auto before = StoredCount(*bench, baseId);
		destroyedHere = 0;
		const auto steps = StorePiece(*a_ref, *bench);
		return std::format("stored {:08X} (workbench {:08X}) with the engine's store: {} | base {:08X} stored {} -> {} | destroyed={} disabled={} deleted={}", id, bench->GetFormID(), steps, baseId,
			before, StoredCount(*bench, baseId), destroyedHere == id, a_ref->IsDisabled(), a_ref->IsDeleted());
	}

	std::string StackForDev(RE::TESObjectREFR* a_child, RE::TESObjectREFR* a_parent)
	{
		static REL::Relocation<RE::BGSKeyword**> stack{ STACK_KEYWORD };
		if (!a_child || !a_parent || a_child == a_parent || !*stack) {
			return "error: no such references (or no stack keyword)";
		}
		a_child->SetLinkedRef(a_parent, *stack);  // as the engine's placement links a piece it stacks on another
		return std::format("{:08X} stands on {:08X} now: the parent has {} stack children", a_child->GetFormID(), a_parent->GetFormID(), StackChildren(*a_parent).size());
	}

	std::string MoveForDev(RE::TESObjectREFR* a_ref, const std::array<float, 3>& a_position, float a_heading)
	{
		if (!a_ref || a_ref->IsDeleted() || a_ref->IsDisabled()) {
			return "error: no such reference, or deleted or disabled already";
		}
		if (!std::isfinite(a_heading) || std::abs(a_heading) > Protocol::MAX_REQUEST_ANGLE) {
			return "error: the heading is more than two turns: no request may say that (Protocol::MAX_REQUEST_ANGLE)";
		}
		const auto id = a_ref->GetFormID();
		const auto from = TransformOf(*a_ref);
		auto       to = from;
		std::copy(a_position.begin(), a_position.end(), std::begin(to.position));
		to.rotation[2] = a_heading;
		if (IsCopy(a_ref) || Blocked(*a_ref)) {
			// The friend's side without the engine's grab: the copy put there as a drop leaves it, and the move asked.
			const auto key = KeyOfCopy(id);
			const auto benchId = BenchOfCopy(*a_ref);
			if (!AdmitsCopy(*a_ref) || !key || benchId == 0) {
				return std::format("error: {:08X} is a copy, but not one whose move is asked of the host ({})", id, WhyNotAdmitted(*a_ref));
			}
			if (IsPendingPiece(id) || GrabHolds(id)) {
				return std::format("error: something is asked of {:08X} already, or it is held", id);
			}
			if (!EditAllowed()) {
				return "error: the host's bSharedWorkshopEdit is off";
			}
			if (!CellReadyFor(*a_ref, to)) {
				return std::format("error: {} is in a cell that isn't loaded here: {:08X} not put there and not asked (a drop there is put back)", PlaceText(to), id);
			}
			PlaceCopy(*a_ref, to);
			const auto seq = AskMove(*a_ref, *key, benchId, from, to);
			if (!seq) {
				PlaceCopy(*a_ref, from);
				return "error: too many requests wait: not asked, the copy put back";
			}
			return std::format("copy {:08X} put at {} (from {}) and its move asked of the host as request {}", id, PlaceText(to), PlaceText(from), *seq);
		}
		// The host's side on a piece of ours: exactly what a friend's request runs, its refusals too.
		const auto bench = BenchOf(*a_ref);
		if (!bench) {
			return std::format("error: {:08X} is no workshop piece linked to a workbench: not moved", id);
		}
		Protocol::WorkshopRequest request;
		request.op = Protocol::WorkshopRequestOp::kMove;
		request.workshop = bench->GetFormID();
		request.target = id;
		std::copy(std::begin(to.position), std::end(to.position), request.position.begin());
		std::copy(std::begin(to.rotation), std::end(to.rotation), request.rotation.begin());
		const ServingScope serving;
		const auto facts = FactsOf(request);
		const auto move = MoveFactsOf(request, facts.targetAtBench);
		if (const auto why = SharedMove::Refusal(facts, move)) {
			return std::format("refused: {} (hostHolds={} tied={} picked={} actor={} power={} stacked={} inArea={} inReach={} cellReady={} {}): {:08X} not moved", Protocol::Name(*why),
				move.hostHolds, move.tiedToHeld, move.targetPicked, move.actor, move.power, move.stacked, move.inArea, move.inReach, move.cellReady, TargetText(move.target), id);
		}
		const auto fromCell = CellIdOf(*a_ref);
		const auto steps = MovePiece(*a_ref, *bench, to);
		const auto now = TransformOf(*a_ref);
		return std::format("moved {:08X} (workbench {:08X}) from {} to {}: {} | arrived={} at {} | cell {:08X} -> {:08X}", id, bench->GetFormID(), PlaceText(from), PlaceText(to), steps, SharedMove::Arrived(now, to),
			PlaceText(now), fromCell, CellIdOf(*a_ref));
	}

	void SetGrabForDev(bool a_on)
	{
		grabsCopies.store(a_on);
		REX::INFO("WorkshopSync: wsmode grab {}: the host's copies {} picked up in workshop mode here", a_on ? "on" : "off", a_on ? "may be" : "are not");
	}

	std::string StoredForDev(RE::TESObjectREFR* a_bench, RE::TESObjectREFR* a_use)
	{
		if (!IsWorkbenchAnchor(a_bench)) {
			return "error: not a workbench";
		}
		const auto data = WorkshopDataOf(a_bench);
		if (!data) {
			return "error: the workbench has no workshop data yet (open its workshop once)";
		}
		if (a_use) {
			if (a_use->IsDeleted() || IsCopy(a_use)) {
				return "error: a deleted reference, or a copy of a friend's piece";
			}
			static REL::Relocation<UseDeletedFn> use{ USE_DELETED_ITEM };
			const auto                           base = a_use->GetObjectReference();
			const auto                           baseId = base ? base->GetFormID() : 0;
			const auto                           before = StoredCount(*a_bench, baseId);
			const bool                           taken = use(data, *a_use);
			return std::format("used {:08X} (base {:08X}) from the stored list of workbench {:08X}: taken={} {} -> {}", a_use->GetFormID(), baseId, a_bench->GetFormID(), taken, before,
				StoredCount(*a_bench, baseId));
		}
		std::string out = std::format("stored list of workbench {:08X}: {} entries", a_bench->GetFormID(), data->deletedItems.size());
		for (const auto entry : data->deletedItems) {
			if (entry) {
				out += std::format(" {:08X}x{}", entry->formID, entry->count);
			}
		}
		return out;
	}

	std::string FinishForDev(RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_bench)
	{
		if (!a_ref || !a_bench) {
			return "error: no such reference";
		}
		if (IsCopy(a_ref)) {
			return "error: a copy of a friend's piece is never finished as ours";
		}
		if (!a_ref->Get3D()) {
			return "error: the reference has no 3D yet";
		}
		const auto steps = FinishPiece(*a_ref, *a_bench, false);
		return std::format("finished {:08X} at {:08X}: {} | {}", a_ref->GetFormID(), a_bench->GetFormID(), steps, DescribeRef(a_ref));
	}

	void SetSharedModeForDev(std::optional<bool> a_on)
	{
		sharedDev = a_on;
		admitsCopies.store(HandsOver());
	}

	void HoldAnswersForDev(bool a_hold)
	{
		answersHeld = a_hold;
	}

	void LoseAnswersForDev(bool a_lose)
	{
		answersLost = a_lose;
	}

	std::string HeldForDev()
	{
		static REL::Relocation<RE::ObjectRefHandle*> firstEnd{ WIRE_FIRST_END };
		static REL::Relocation<RE::ObjectRefHandle*> target{ WIRE_TARGET };
		static REL::Relocation<std::uint8_t*>        gate{ SCRAP_GATE };
		const auto                                   p = PlacementNow();
		const auto                                   ref = PlacementRef();
		const auto                                   base = ref ? ref->GetObjectReference() : nullptr;
		const auto                                   id = ref ? ref->GetFormID() : 0;
		const auto                                   from = firstEnd->get();
		const auto                                   to = target->get();
		// The wire's own state while one is held (its first end set): the spline status by name, its ends.
		const auto wire = from ? std::format(" wireStatus={} wireFrom={:08X} wireTarget={:08X}", SharedWorkshop::WireStatusName(p.status), from->GetFormID(), to ? to->GetFormID() : 0) :
		                         std::string{};
		return std::format("held={:08X} heldBase={:08X} newItem={} selected={:08X} editing={} canPlace={} placeStatus={}{} scrapGate={}", p.Holds() ? id : 0,
			p.Holds() && base ? base->GetFormID() : 0, p.newItem, id, p.editing, p.canPlace, p.status, wire, *gate);
	}

	std::string ScrapTestForDev(RE::TESObjectREFR* a_ref)
	{
		if (!a_ref) {
			return "error: no such reference";
		}
		// The engine's own test, as the Scrap key asks it (CAN_SCRAP_REF itself is not hooked: its callers are).
		return std::format("scraptest {:08X}: engine={} {} copy={} admitted={}", a_ref->GetFormID(), CanScrap(*a_ref), ScrapParts(*a_ref), IsCopy(a_ref), AdmitsCopy(*a_ref));
	}

	namespace
	{
		// The watched piece's bodies (each collision object under its 3D: the body id, its layer, whether it is in the cell's
		// havok world), for matching against a pick's cast.
		struct Bodies
		{
			std::vector<std::uint32_t> ids;
			std::string                text;
		};

		Bodies BodiesOf(RE::TESObjectREFR& a_ref, RE::NiAVObject* a_root)
		{
			const auto                   refCell = a_ref.GetParentCell();
			const auto                   world = refCell ? refCell->GetbhkWorld() : nullptr;
			Bodies                       out;
			std::vector<RE::NiAVObject*> stack{ a_root };
			std::size_t                  walked = 0;
			while (!stack.empty() && walked++ < 4096) {
				const auto node = stack.back();
				stack.pop_back();
				const auto object = node->collisionObject.get();
				if (const auto collision = object ? object->IsbhkNPCollisionObject() : nullptr) {
					RE::hknpBodyId id{};
					collision->GetBodyId(id);
					std::uint32_t raw = 0;
					std::memcpy(&raw, &id, sizeof(raw));
					const auto body = collision->GetBody();
					const auto layer = body ? (body->m_collisionFilterInfo & 0x7F) : 0xFFu;
					const bool added = world && raw != 0x7FFFFFFF && world->IsBodyAdded(id);
					out.ids.push_back(raw);
					if (out.ids.size() <= 6) {
						out.text += std::format("{}b{}:L{}{}", out.text.empty() ? "" : ",", raw, layer, added ? "" : "(not in world)");
					}
				}
				if (const auto parent = node->IsNode()) {
					for (const auto& child : parent->children) {
						if (child.get()) {
							stack.push_back(child.get());
						}
					}
				}
			}
			return out;
		}

		// Whether the run's cast hit one of these bodies at all, its reference or not.
		bool InCast(const PickRun& a_run, const Bodies& a_bodies)
		{
			const auto kept = (std::min)(static_cast<std::size_t>((std::max)(a_run.castCount, 0)), a_run.cast.size());
			for (std::size_t i = 0; i < kept; ++i) {
				if (std::ranges::find(a_bodies.ids, a_run.cast[i].body) != a_bodies.ids.end()) {
					return true;
				}
			}
			return false;
		}

		// Where a point stands from the run's ray: how far along it, and how far off it.
		std::pair<float, float> AlongAndMiss(const PickRun& a_run, const RE::NiPoint3& a_point)
		{
			const auto  to = RE::NiPoint3{ a_point.x - a_run.from.x, a_point.y - a_run.from.y, a_point.z - a_run.from.z };
			const float length = std::sqrt(a_run.dir.x * a_run.dir.x + a_run.dir.y * a_run.dir.y + a_run.dir.z * a_run.dir.z);
			const auto  unit = length > 0.0f ? RE::NiPoint3{ a_run.dir.x / length, a_run.dir.y / length, a_run.dir.z / length } : RE::NiPoint3{};
			const float along = to.x * unit.x + to.y * unit.y + to.z * unit.z;
			const auto  off = RE::NiPoint3{ to.x - along * unit.x, to.y - along * unit.y, to.z - along * unit.z };
			return { along, std::sqrt(off.x * off.x + off.y * off.y + off.z * off.z) };
		}

		// Whether the run's search reached the reference (its hits as the search met them).
		bool SearchReached(const PickRun& a_run, std::uint32_t a_ref)
		{
			const auto kept = (std::min)(a_run.count, static_cast<std::uint32_t>(a_run.hits.size()));
			for (std::uint32_t i = 0; i < kept; ++i) {
				if (a_run.hits[i].ref == a_ref) {
					return true;
				}
			}
			return false;
		}
	}

	std::string PickForDev(std::optional<RE::TESObjectREFR*> a_watch)
	{
		// The piece described below: the one watched now, or with "off" the one that was (the last runs are of it).
		auto watched = pickWatch.load();
		if (a_watch) {
			const auto was = pickWatch.exchange(*a_watch ? (*a_watch)->GetFormID() : 0);
			watched = *a_watch ? (*a_watch)->GetFormID() : was;
		}
		PickRun run;
		PickRun wire;
		{
			std::scoped_lock l{ pickLock };
			run = generalPick.last;
			wire = wirePick.last;
		}
		const auto now = std::chrono::steady_clock::now();
		auto       out = std::format("pick watch={:08X} runs={} copyHits={} copyRefused={} picksAdmitted={} filterAdmitted={} filterOtherBench={} standInsPassed={} openBench={:08X}",
				  pickWatch.load(), pickRuns.load(), pickCopyHits.load(), pickCopyRefused.load(), picksAdmitted.load(), filterAdmitted.load(), filterOtherBench.load(), standInsPassed.load(),
				  OpenBench());
		const bool ran = run.at != std::chrono::steady_clock::time_point{};
		if (ran) {
			const auto ago = std::chrono::duration_cast<std::chrono::milliseconds>(now - run.at).count();
			out += std::format(" | last run {} ms ago: ray from ({:.0f}, {:.0f}, {:.0f}) along ({:.3f}, {:.3f}, {:.3f}) cell={:08X}; {}; picked={:08X}; {}", ago, run.from.x, run.from.y,
				run.from.z, run.dir.x, run.dir.y, run.dir.z, run.cell, DescribeHits(run), run.picked, DescribeCast(run));
		} else {
			out += " | no run yet (workshop mode not up, idle and unhooked?)";
		}
		// The wire pick's last run (it runs each frame the placement item is a wire): picked is the wire's target.
		const bool wireRan = wire.at != std::chrono::steady_clock::time_point{};
		out += std::format(" | wire pick runs={} targets={} copyYes={} copyNo={}", wirePickRuns.load(), wireTargets.load(), wireFilterCopyYes.load(), wireFilterCopyNo.load());
		if (wireRan) {
			const auto ago = std::chrono::duration_cast<std::chrono::milliseconds>(now - wire.at).count();
			out += std::format(": wire run {} ms ago: ray from ({:.0f}, {:.0f}, {:.0f}) along ({:.3f}, {:.3f}, {:.3f}); {}; target={:08X}; {}", ago, wire.from.x, wire.from.y, wire.from.z,
				wire.dir.x, wire.dir.y, wire.dir.z, DescribeHits(wire), wire.picked, DescribeCast(wire));
		}
		// Where the watched piece stands from each ray: how far along it, how far off it (its bound's center), against its radius.
		const auto ref = watched ? SaveGuard::LookUp<RE::TESObjectREFR>(watched) : nullptr;
		const auto root = ref ? ref->Get3D() : nullptr;
		if (!root) {
			return watched ? out + std::format(" | {:08X}: no 3D", watched) : out;
		}
		const auto bodies = BodiesOf(*ref, root);
		const auto center = root->worldBound.center;
		const auto cell = ref->GetParentCell();
		if (ran) {
			const auto [along, miss] = AlongAndMiss(run, center);
			out += std::format(" | {:08X}: bodies {} [{}] inCast={}", watched, bodies.ids.size(), bodies.ids.empty() ? "none: no collision" : bodies.text, InCast(run, bodies));
			out += std::format(" | {:08X}: center ({:.0f}, {:.0f}, {:.0f}) radius={:.0f} along={:.0f} miss={:.0f} cell={:08X} copy={} blocked={} hit={}", watched, center.x, center.y, center.z,
				root->worldBound.fRadius, along, miss, cell ? cell->GetFormID() : 0, IsCopy(ref), Blocked(*ref), SearchReached(run, watched));
		}
		if (wireRan) {
			const auto [along, miss] = AlongAndMiss(wire, center);
			out += std::format(" | wire {:08X}: radius={:.0f} along={:.0f} miss={:.0f} inCast={} reached={} target={}", watched, root->worldBound.fRadius, along, miss, InCast(wire, bodies),
				SearchReached(wire, watched), wire.picked == watched);
		}
		return out;
	}

	std::optional<PlacingRules::Held> HeldPiece()
	{
		const auto now = PlacementNow();
		const auto player = now.Holds() ? RE::PlayerCharacter::GetSingleton() : nullptr;
		const auto here = player ? player->GetParentCell() : nullptr;
		const auto ref = here ? PlacementRef() : nullptr;
		const auto base = ref ? ref->GetObjectReference() : nullptr;
		// Where it is drawn: the engine moves a held piece's 3D, and its reference only as it is put down.
		const auto root = base ? ref->Get3D() : nullptr;
		if (!root || IsWire(base) || (base->inGameFormFlags & 1) == 0 || !Buildable(base)) {
			return std::nullopt;  // (nor one whose piece no friend's game would take once it is put down: seen, and then gone)
		}
		PlacingRules::Matrix turn{};
		for (std::size_t row = 0; row < 3; ++row) {
			for (std::size_t column = 0; column < 3; ++column) {
				turn[row][column] = root->world.rotate.entry[row][column];
			}
		}
		const auto& at = root->world.translate;
		const auto  space = SpaceOf(here);
		return PlacingRules::Held{ .base = base->GetFormID(), .cell = here->IsInterior() ? space : 0, .worldspace = here->IsInterior() ? 0 : space, .position = { at.x, at.y, at.z },
			.rotation = PlacingRules::AnglesOf(turn), .scale = ref->refScale / 100.0f, .canPlace = now.canPlace };
	}

	std::string DescribeShared()
	{
		return std::format("shared workshop: rule={} edit={} dev={} hostId={} hostGone={} handsOver={} serves={} hooks={} pickRuns={} pickCopyHits={} pickCopyRefused={} filterAdmitted={} filterOtherBench={} standInsPassed={} picksAdmitted={} wirePickRuns={} wireTargets={} wireFilterCopyYes={} wireFilterCopyNo={} grabsRefused={} storesRefused={} scrapsRefused={} scrapsAsked={} storesAsked={} scrapAllRefused={} scrapAllRun={} scrapKeys={} scrapKeyNo={} requestsSent={} requestsHeld={} buildsTakenBack={} wiresAsked={} wiresMixed={} wiresDetached={} pending={} dropped={} answersApplied={} answersRefused={} answersLate={} answersUnknown={} adopted={} adoptsDeferred={} adoptMissing={} benchesTaught={} made={} strays={} | host: served={} refused={} making={} held={} finished={} steps={} wiresMade={} wiresCounted={} wiresUncounted={} wiresOffUncounted={} wiresCountedAtRemoval={} scrapsServed={} storesServed={} eventsPosted={} eventsDropped={}",
			HostRules::Get().sharedWorkshop, EditAllowed(), sharedDev ? (*sharedDev ? "on" : "off") : "host", hostId.load(), hostGone, HandsOver(), Serves(), picksInstalled, pickRuns.load(), pickCopyHits.load(), pickCopyRefused.load(), filterAdmitted.load(), filterOtherBench.load(), standInsPassed.load(), picksAdmitted.load(), wirePickRuns.load(), wireTargets.load(), wireFilterCopyYes.load(), wireFilterCopyNo.load(), grabsRefused.load(),
			storesRefused.load(), scrapsRefused.load(), scrapsAsked.load(), storesAsked.load(), scrapAllRefused.load(), scrapAllRun.load(), scrapKeys.load(), scrapKeyNo.load(), requestsSent, requestsHeld, buildsTakenBack, wiresAsked, wiresMixed, wiresDetached, requests.Waiting(), requests.Dropped(), answersApplied, answersRefused, answersLate, answersUnknown, adoptedHere,
			adoptsDeferred, adoptMissing, taught.Size(), madeHere.Size(), straysFound, requestsServed, requestsRefused, making.size(), answersHeld, finishedHere, finishSteps, wiresMadeHere, wiresCounted, wiresUncounted, wiresOffUncounted, wiresCountedAtRemoval,
			scrapsServed, storesServed, eventsPosted.load(), eventsDropped.load()) +
		       std::format(" | move: grab={} grabsAdmitted={} grabHeld={:08X} movesAsked={} movesWaiting={} movesLeft={} movesPutBack={} movesHeldBack={} movesServed={} | link: resent={} reasked={} lateAdopted={} late={} lateLeft={} withdrawsAsked={} withdrawn={} goneSince={} answeredAgain={} answeredAtSpot={} servedKept={} lose={} wiresReportedAgain={} editsResent={} editsOvertaken={}", grabsCopies.load() ? "on" : "off", grabsAdmitted.load(),
				   GrabbedCopy(), movesAsked, movesWaiting.size(), movesLeft, movesPutBack, heldBack.size(), movesServed, requestsResent, requestsReasked, answersLateAdopted, requests.Late(), lateLeft, withdrawsAsked, withdrawn, buildsGoneSince, answeredAgain, answeredAtSpot, served.Size(), answersLost, wiresReportedAgain, editsResent, editsOvertaken) +
		       std::format(" | away: told={} builds={} edits={} words={} adopted={} removed={} gone={} wiresOff={}", waitsTold, waitingOwn.Size(), waitingEdits.size(), waitingWords.size(),
				   waitedAdopted, waitedRemoved, waitedGone, wiresWaiting) +
		       std::format(" | hidden: watched={} shown={}", hiddenCopies.Size(), hiddenShown);
	}

	void InstallProduce()
	{
		if (originalProducePowered) {
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the produce check's hook ({} bytes free); the Castle's radio stays off here when the host powers it", trampoline.free_size());
			return;
		}
		const auto site = HookChain::Site(CAN_PRODUCE.id(), CAN_PRODUCE_IS_POWERED_CALL, IS_POWERED.address());
		if (!HookChain::Note(HookChain::AtCall(site, IS_POWERED.address()), "WorkshopSync: the produce check's IsPowered")) {
			REX::WARN("WorkshopSync: the produce check doesn't ask Workshop::IsPowered where 1.11.240 does (another plugin's patch?); the Castle's radio stays off here when the host powers it");
			return;
		}
		originalProducePowered = reinterpret_cast<IsPoweredFn>(trampoline.write_call<5>(site, &ProducePoweredHook));
		REX::INFO("WorkshopSync: produce check hooked ({:X}+{:X}): what the host powers at its settlements counts as powered here", CAN_PRODUCE.address(), CAN_PRODUCE_IS_POWERED_CALL);
	}

	void InstallLights()
	{
		if (originalLightPowered) {
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the light maker's hook ({} bytes free); a friend's light bulb glows but casts no light here", trampoline.free_size());
			return;
		}
		const auto site = HookChain::Site(GENERATE_LIGHT.id(), GENERATE_LIGHT_IS_POWERED_CALL, IS_POWERED.address());
		if (!HookChain::Note(HookChain::AtCall(site, IS_POWERED.address()), "WorkshopSync: the light maker's IsPowered")) {
			REX::WARN("WorkshopSync: the light maker doesn't ask Workshop::IsPowered where 1.11.240 does (another plugin's patch?); a friend's light bulb glows but casts no light here");
			return;
		}
		originalLightPowered = reinterpret_cast<IsPoweredFn>(trampoline.write_call<5>(site, &LightPoweredHook));
		REX::INFO("WorkshopSync: light maker hooked ({:X}+{:X}): a friend's light shown powered here casts its light", GENERATE_LIGHT.address(), GENERATE_LIGHT_IS_POWERED_CALL);
	}

	// ---- A friend's E at the host's workbench (SharedWorkshop::OpensHostBench) ----------------------------------------
	//
	// A friend whose own game doesn't own the host's settlement: the workbench's activation is blocked there (WorkshopScript.OnLoad
	// blocks it while OwnedByPlayer is false), and its OnActivate shows CheckOwnership's refusal and opens nothing. That activation
	// is kept from the scripts and workshop mode opened with the engine's own Workshop::StartWorkshop, which reads no owner. The
	// friend's game owns nothing more than before: no script variable, no owner, no activation flag of the workbench is changed.
	namespace
	{
		// TESObjectREFR::ActivateRef (+5144B0 in 1.11.240) sends the scripts' activate event at +0x42B through
		// TESObjectREFR_Events::SendActivate (+52B880: TESActivateEvent{target, actionRef}, which the Papyrus VM turns into
		// OnActivate), for every activation, and only then reads the target's blocked flag (TESObjectREFR::IsActivationBlocked,
		// +514430: the block keyword or the extra flag BlockActivation sets); blocked, it returns false without the base form's
		// Activate. Workshop::StartWorkshop (+3960A0) starts workshop mode at the reference it is given: input layers, the menu
		// tree, the shared container, the WorkshopModeEvent; no owner, keyword or activation flag is read. Read from the
		// disassembly, not run.
		constexpr REL::ID     ACTIVATE_REF{ 2201147 };
		constexpr std::size_t ACTIVATE_REF_EVENT_CALL = 0x42B;
		constexpr REL::ID     SEND_ACTIVATE{ 2201555 };
		constexpr REL::ID     IS_ACTIVATION_BLOCKED{ 2201146 };
		// The workshop key (TogglePOVHandler's hold, and Workshop::StartNearbyWorkshop 2194880 after it) finds the workbench with
		// Workshop::FindNearbyWorkshop (+37D5C0): the nearest valid one, then at +0x3E IsActivationBlocked; blocked (and a
		// player check at +0x47 false), it answers kActivationBlocked and nothing starts. Read from the disassembly, not run.
		constexpr REL::ID     FIND_NEARBY_WORKSHOP{ 2194879 };
		constexpr std::size_t FIND_NEARBY_BLOCKED_CALL = 0x3E;

		using SendActivateFn = void (*)(RE::NiPointer<RE::TESObjectREFR>&, RE::NiPointer<RE::TESObjectREFR>&);
		using BlockedFn = bool (*)(RE::TESObjectREFR*);
		SendActivateFn             originalSendActivate = nullptr;
		BlockedFn                  originalNearbyBlocked = nullptr;
		std::atomic<std::uint32_t> benchUsesTaken{ 0 };  // our E at the host's workbench kept from our scripts
		std::uint32_t              benchOpens = 0;       // ...and workshop mode opened there (the main thread)
		std::uint32_t              benchOpensLate = 0;   // ...but by the next frame no longer to be opened: nothing opened
		std::atomic<std::uint32_t> benchKeyOpens{ 0 };   // the workshop key's search let through at the host's workbench

		bool ActivationBlocked(RE::TESObjectREFR* a_ref)
		{
			static REL::Relocation<BlockedFn> fn{ IS_ACTIVATION_BLOCKED };
			return fn(a_ref);
		}

		// The facts, on whatever thread the engine activates: the hooks' copies of the session's state (admitsCopies, the host's
		// settlements as published, the workbenches answered as not the host's), never the main thread's own.
		SharedWorkshop::BenchUse BenchUseOf(RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_by)
		{
			SharedWorkshop::BenchUse use;
			use.byPlayer = a_by && a_by->IsPlayerRef();
			use.workbench = use.byPlayer && IsWorkbenchAnchor(a_ref);
			if (!use.workbench) {
				return use;
			}
			const auto id = a_ref->GetFormID();
			use.handsOver = admitsCopies.load();
			{
				std::scoped_lock l{ hostOwnedLock };
				use.hostSaysOwned = std::ranges::binary_search(hostOwned, id);
			}
			if (!use.handsOver || !use.hostSaysOwned) {
				return use;  // (no engine read for a settlement that isn't the host's)
			}
			{
				std::scoped_lock l{ copyIdsLock };
				use.taughtNotOwned = notOwnedBenches.contains(id);
			}
			use.activationBlocked = ActivationBlocked(a_ref);
			use.ownedHere = OwnBench(a_ref);
			use.inWorkshopMode = OpenMenus::Open(OpenMenus::Menu::kWorkshop);
			return use;
		}

		// Every start of workshop mode the engine makes goes to Workshop::StartWorkshop from one of two places: the workshop
		// key's call (Workshop::StartNearbyWorkshop, +37D640, at +0x3C: +37D67C, E8) and the jump +37E390 ends with (at +0xC:
		// +37E39C, E9; the exit's bytes from +37E3A1 on are another path's). Both are hooked, each as what it is, so a friend
		// whose own save owns the settlement is asked too (OpenHostBench, ours, asks for itself). The bytes are 1.11.240's
		// (tools/addrcheck.ps1 checks them).
		constexpr REL::ID START_WORKSHOP{ 2195134 };
		struct StartSite
		{
			REL::ID     function;
			std::size_t offset;
			bool        jump;  // a tail jump, not a call
		};
		constexpr std::array<StartSite, 2> START_SITES{ { { REL::ID{ 2194880 }, 0x3C, false }, { REL::ID{ 2194903 }, 0xC, true } } };
		using StartWorkshopFn = void (*)(RE::TESObjectREFR*);
		StartWorkshopFn            originalStartWorkshop = nullptr;
		std::uint32_t              startSitesHooked = 0;
		std::atomic<std::uint32_t> startsRefused{ 0 };  // workshop mode not started: the host hasn't let our player build there

		// The start not made, said on the main thread (the engine may start workshop mode from a script's thread).
		void SayStartRefused(std::uint32_t a_bench)
		{
			startsRefused.fetch_add(1);
			MainThread::Post([a_bench] {
				REX::INFO("WorkshopSync: workshop mode not opened at the host's workbench {:08X}: the host hasn't let our player build there", a_bench);
				Hud::Notify(Text::Get("workshop.shared.no_right"));
			});
		}

		void StartWorkshopHook(RE::TESObjectREFR* a_bench)
		{
			if (a_bench && RefusesOpening(a_bench->GetFormID())) {
				SayStartRefused(a_bench->GetFormID());
				return;
			}
			originalStartWorkshop(a_bench);
		}

		// ---- Our copies of friends' armor racks (ArmorRacks.h) ----

		ArmorRacks::Holds          rackHolds;
		Clock::time_point          nextRackLook{};
		std::uint32_t              racksHeld = 0;         // times one was held still, shut and emptied
		std::atomic<std::uint32_t> rackPressesKept{ 0 };  // presses kept from a copy's script
		constexpr auto             RACK_LOOK_EVERY = std::chrono::milliseconds(250);

		// ---- The armor on armor racks (RackGearShare.h) ----

		RackGearShare::Reporter rackReporter;  // ours, for our friends
		std::uint64_t           rackLooks = 0;   // at our racks (TellRacks)
		std::size_t             racksRead = 0;   // in the last of them
		RackGearShare::Heard    racksHeard;    // theirs, as they said
		RackGearShare::Dressed  racksDressed;  // our copies of theirs with armor on
		std::uint32_t           rackGearSent = 0;
		std::uint32_t           rackGearRefused = 0;    // said of a rack this game built: never shown
		std::uint32_t           rackGearDressed = 0;    // dressings
		std::uint32_t           rackGearBack = 0;       // things that got out of a copy, taken back
		std::uint32_t           rackGearUnsure = 0;     // ...and left where they were, not told apart from someone's own
		std::uint32_t           rackGearReturned = 0;   // things put into a copy, given back
		std::uint32_t           racksRemade = 0;        // copies taken away and made again
		std::uint32_t           rackGearLogged = 0;
		constexpr std::uint32_t RACK_GEAR_LOG_MAX = 64;

		// What got out of a copy, or into one, from the event's thread (RackGearShare::Moves).
		std::mutex                 rackMovesLock;
		RackGearShare::Moves       rackMoves;           // (under rackMovesLock)
		std::atomic<std::uint32_t> racksWatched{ 0 };   // how many copies it watches: none, and an event asks no lock

		// Above 0 while our own code changes what a copy, or someone who took from one, holds. The game says each change on the
		// thread that makes it, in the call.
		thread_local int rackWork = 0;
		struct RackWork
		{
			RackWork() { ++rackWork; }
			~RackWork() { --rackWork; }
			RackWork(const RackWork&) = delete;
			RackWork& operator=(const RackWork&) = delete;
		};

		// Every copy that stands is watched, dressed or bare: what is put into a bare one would go as it is next dressed.
		void WatchRacks(std::unordered_set<std::uint32_t> a_standing)
		{
			racksDressed.Each([&](std::uint32_t a_id, const RackGearShare::Dressed::Copy& a_copy) {
				if (!a_copy.given.empty()) {
					a_standing.insert(a_id);  // one waiting to be deleted, too
				}
			});
			std::scoped_lock l{ rackMovesLock };
			rackMoves.Watch(std::move(a_standing));
			racksWatched = static_cast<std::uint32_t>(rackMoves.Watched());
		}

		// A copy just made, or found: from now on, not from the next look.
		void WatchRack(const Copy& a_copy)
		{
			if (a_copy.id != 0 && IsRackBase(RE::TESForm::GetFormByID(a_copy.base))) {
				std::scoped_lock l{ rackMovesLock };
				rackMoves.WatchToo(a_copy.id);
				racksWatched = static_cast<std::uint32_t>(rackMoves.Watched());
			}
		}

		// None any more: the session ends, or the world goes.
		void ForgetRackMoves()
		{
			std::scoped_lock l{ rackMovesLock };
			rackMoves.Clear();
			racksWatched = 0;
		}

		void ForgetRackGear(const Key& a_key) { racksHeard.Forget(a_key); }

		bool SayRackGear() { return rackGearLogged++ < RACK_GEAR_LOG_MAX; }

		// What got out of the copies, or into them, put right (RackGearShare::Judge). Before anything is emptied or let go.
		void SettleRackMoves()
		{
			std::vector<RackGearShare::Move> moves;
			{
				std::scoped_lock l{ rackMovesLock };
				moves = rackMoves.Take();
			}
			const RackWork ours;
			for (const auto& move : moves) {
				const auto given = racksDressed.GivenOf(move.copy);
				if (move.in) {
					const RE::NiPointer<RE::TESObjectREFR> rack{ SaveGuard::LookUp<RE::TESObjectREFR>(move.copy) };
					const RE::NiPointer<RE::TESObjectREFR> from{ SaveGuard::LookUp<RE::TESObjectREFR>(move.other) };
					const bool back = rack && Equipment::ReturnFromRack(rack->As<RE::Actor>(), from.get(), given, move.item, move.count);
					rackGearReturned += back ? 1 : 0;
					REX::WARN("WorkshopSync: {} of {:08X} put into copy {:08X}, a friend's armor rack, by {:08X}: {}", move.count, move.item, move.copy, move.other,
						back ? "given back" : "not found in it");
					continue;
				}
				RackGearShare::Taking taking;
				if (move.other != 0) {
					const RE::NiPointer<RE::TESObjectREFR> holder{ SaveGuard::LookUp<RE::TESObjectREFR>(move.other) };
					taking = Equipment::TakeBackRackGear(holder.get(), given, move.item, move.count);
				} else if (const RE::NiPointer<RE::TESObjectREFR> loose{ SaveGuard::LookUp<RE::TESObjectREFR>(move.ref) };
						   loose && loose->IsCreated() && !loose->IsDeleted() && BaseIdOf(*loose) == move.item && std::ranges::contains(given, move.item, &RackGearShare::Given::item)) {
					Bury(*loose);
					taking = { RackGearShare::Take::kTake, 0, move.count };
				} else if (std::ranges::contains(given, move.item, &RackGearShare::Given::item)) {
					taking = { RackGearShare::Take::kUnsure };
				}
				if (taking.what == RackGearShare::Take::kNotOurs) {
					continue;
				}
				const bool took = taking.what == RackGearShare::Take::kTake;
				++(took ? rackGearBack : rackGearUnsure);
				racksDressed.TakenBack(move.copy, move.item, move.count);
				REX::WARN("WorkshopSync: {} of {:08X} left copy {:08X}, a friend's armor rack, for {:08X}: {}", move.count, move.item, move.copy, move.other != 0 ? move.other : move.ref,
					took ? "taken back" : "left there, as it can't be told apart from their own");
			}
		}

		// The piece as our copy of it stands, to make it again.
		std::optional<Protocol::WorkshopItem> RackPieceOf(const Key& a_key, const Copy& a_copy)
		{
			const auto now = StandingOf(a_copy);
			if (!now) {
				return std::nullopt;
			}
			Protocol::WorkshopItem piece{ .playerId = a_key.first, .refId = a_key.second, .base = a_copy.base };
			{
				std::scoped_lock l{ copyIdsLock };
				piece.workshop = copyBenches.Of(a_copy.id);
			}
			piece.position[0] = now->at.position[0];
			piece.position[1] = now->at.position[1];
			piece.position[2] = now->at.position[2];
			piece.rotation[0] = now->at.rotation[0];
			piece.rotation[1] = now->at.rotation[1];
			piece.rotation[2] = now->at.rotation[2];
			piece.scale = now->at.scale;
			return piece;
		}

		// A copy is let go of, and its piece gets in line to be made again: now, or when its cell loads.
		void RemakeRack(std::uint32_t a_id, const RackGearShare::Dressed::Copy& a_dressed)
		{
			++racksRemade;
			graveyard.EraseIf([&](const Copy& a_copy) { return a_copy.id == a_id; });
			const auto it = copies.find(a_dressed.key);
			if (it == copies.end() || it->second.id != a_id) {
				return;  // removed meanwhile (scrapped, or made again): nothing to put back
			}
			ForgetCopy(it->second);
			copies.erase(it);
			inbox.Arrive(a_dressed.key, a_dressed.piece);
		}

		RackGearShare::Dressed::There RackThere(std::uint32_t a_id)
		{
			using There = RackGearShare::Dressed::There;
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			if (!ref) {
				return There::kUnloaded;
			}
			// (Its cell unloaded and loaded again between two looks, it is a new reference under its number, as dressed as before.)
			const auto copy = racksDressed.Find(a_id);
			const auto base = ref->GetObjectReference();
			return ref->IsDeleted() || !copy || !base || base->GetFormID() != copy->base ? There::kDeleted : There::kLoaded;
		}

		// One whose cell unloaded while it was dressed: the record its cell keeps of it, with the armor, goes, as a buried one's
		// does (SaveGuard::KeepBuried drops it, and LookAtBuried buries it should it come back all the same).
		void DropRackRecord(std::uint32_t a_id, const RackGearShare::Dressed::Copy& a_dressed)
		{
			SaveGuard::KeepBuried(a_id, a_dressed.base);
			buriedBook.Add(a_id, a_dressed.base, { a_dressed.piece.position[0], a_dressed.piece.position[1], a_dressed.piece.position[2] });
			RemakeRack(a_id, a_dressed);
			if (SayRackGear()) {
				REX::INFO("WorkshopSync: copy {:08X}, a friend's armor rack, unloaded dressed: its record dropped, made again when its cell loads", a_id);
			}
		}

		// Everything out of a copy. True when nothing we put on it is left.
		bool EmptyRack(std::uint32_t a_id)
		{
			const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
			const auto                             copy = racksDressed.Find(a_id);
			if (!ref || !copy) {
				return false;
			}
			const RackWork ours;
			EmptyNow(*ref);
			return ref->inventoryList && !InventoryStacks::FindStack(ref.get(), [&](RE::TESBoundObject* a_object, RE::ExtraDataList*) {
				return std::ranges::contains(copy->given, a_object->GetFormID(), &RackGearShare::Given::item);
			});
		}

		// One taken away there and then, and made again.
		void TakeOutRack(std::uint32_t a_id, const RackGearShare::Dressed::Copy& a_dressed)
		{
			if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) }) {
				Delete(ref.get(), "a friend's armor rack, made again");
			}
			RemakeRack(a_id, a_dressed);
			REX::INFO("WorkshopSync: copy {:08X}, a friend's armor rack, taken away with its armor and made again", a_id);
		}

		// One of our copies of friends' racks: dressed, emptied or made again as its builder's game says and as it stands. True
		// when it was dressed. a_mayDress: none was yet in this look (item work is spread).
		bool DressRackCopy(const Key& a_key, const Copy& a_copy, RE::Actor& a_actor, bool a_shut, bool a_mayDress, Clock::time_point a_now)
		{
			auto on = racksDressed.Find(a_copy.id);
			if (on) {
				if (auto piece = RackPieceOf(a_key, a_copy)) {
					on->piece = std::move(*piece);  // our friend may have moved it
				}
			}
			RackGearShare::Now now{ .handle = a_actor.GetHandle().get_handle(), .alive = !a_actor.IsDead(false), .shut = a_shut, .ready = a_mayDress };
			if (on && !on->given.empty()) {
				const auto worn = Equipment::Read(&a_actor);
				now.wears = std::ranges::all_of(on->given, [&](const RackGearShare::Given& a_given) { return a_given.count > 0 && std::ranges::binary_search(worn, a_given.item); });
			}
			const auto want = racksHeard.Of(a_key);
			switch (racksDressed.Next(a_copy.id, now, want, a_now)) {
			case RackGearShare::Step::kNone:
				return false;
			case RackGearShare::Step::kEmpty:
				if (EmptyRack(a_copy.id)) {
					racksDressed.Emptied(a_copy.id);
					return false;
				}
				[[fallthrough]];  // the game won't empty it: it goes
			case RackGearShare::Step::kRemake:
			{
				const auto dressed = *racksDressed.Find(a_copy.id);
				racksDressed.Forget(a_copy.id);
				TakeOutRack(a_copy.id, dressed);
				return false;
			}
			case RackGearShare::Step::kDress:
				break;
			}
			auto       piece = RackPieceOf(a_key, a_copy);
			const auto base = a_actor.GetObjectReference();
			if (!piece || !base || IsWorkshopObject(&a_actor) || !Equipment::MayChange(&a_actor, OwnGear::Change::kDressRack) || !Equipment::ReadyForItems(&a_actor, "a friend's armor rack")) {
				return false;
			}
			const RackWork                   ours;
			const WorldSync::OwnContainerWork ourWork;
			EmptyNow(a_actor);
			const auto as = *want;
			auto&      dressed = racksDressed.Begin(a_copy.id, a_key, now.handle, base->GetFormID(), as, a_now);
			dressed.piece = std::move(*piece);
			const auto worn = Equipment::DressRack(&a_actor, as, dressed.given);
			++rackGearDressed;
			if (SayRackGear()) {
				REX::INFO("WorkshopSync: copy {:08X}, player {}'s armor rack {:08X}, dressed: {} of {} things on ({} given)", a_copy.id, a_key.first, a_key.second, worn, as.items.size(),
					dressed.given.size());
			}
			return true;
		}

		// What our own racks wear, for our friends.
		void TellRacks(Clock::time_point a_now)
		{
			if (!rackReporter.Due(a_now)) {
				return;
			}
			++rackLooks;
			std::vector<RackGearShare::Entry> racks;
			for (const auto bench : NotedBenches()) {
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				for (const auto& child : children->linkedChildren) {
					const auto ref = child.REFR.get();
					const auto actor = ref && child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD ? ref->As<RE::Actor>() : nullptr;
					if (!actor || !IsRackBase(actor->GetObjectReference()) || !OwnPiece(*actor, false, true)) {
						continue;
					}
					if (auto rack = Equipment::ReadRack(actor)) {
						racks.push_back(std::move(*rack));
					}
				}
			}
			racksRead = racks.size();
			const auto gone = [](std::uint32_t a_ref) {
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
				return ref && (ref->IsDeleted() || !IsRackBase(ref->GetObjectReference()) || IsCopy(ref));
			};
			for (auto& chunk : RackGearShare::Chunks(rackReporter.Look(racks, gone, a_now))) {
				const auto count = chunk.size();
				std::scoped_lock l{ outLock };
				if (outgoing.Push({ Protocol::Encode(Protocol::RackGears{ 0, std::move(chunk) }, Protocol::MessageType::kReportRackGear), 0 })) {
					rackGearSent += static_cast<std::uint32_t>(count);
				} else {
					rackReporter.SendAll();  // the line is full: said again at the next look
				}
			}
		}

		// For the dev channel: what TellRacks asks of one of our racks, answered one by one, so a rack that is never told says why.
		std::string DescribeOwnRack(RE::Actor& a_rack)
		{
			const auto id = a_rack.GetFormID();
			const auto bench = BenchOf(a_rack);
			bool       listed = false;
			if (const auto children = bench && bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr) {
				listed = std::ranges::any_of(children->linkedChildren, [&](const auto& a_child) {
					return a_child.keyword && a_child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD && a_child.REFR.get().get() == &a_rack;
				});
			}
			const auto  read = Equipment::ReadRack(&a_rack);
			std::string worn;
			for (const auto item : read ? read->items : std::vector<std::uint32_t>{}) {
				worn += std::format("{}{:08X}", worn.empty() ? "" : ",", item);
			}
			return std::format("{:08X} rack={} copy={} own={} bench={:08X} benchLooked={} benchData={} listed={} items={} worn={} told={} looks={} racksRead={} racksTold={}", id, IsRackBase(a_rack.GetObjectReference()) ? 1 : 0,
				IsCopy(&a_rack) ? 1 : 0, OwnPiece(a_rack, false, true) ? 1 : 0, bench ? bench->GetFormID() : 0, bench && powerBenches.contains(bench->GetFormID()) ? 1 : 0, WorkshopDataOf(bench) ? 1 : 0, listed ? 1 : 0,
				a_rack.inventoryList ? 1 : 0, worn.empty() ? "-" : worn, rackReporter.Has(id) ? 1 : 0, rackLooks, racksRead, rackReporter.Size());
		}

		// The session ends, or its building goes: every copy is bare before it goes.
		void UndressRacks()
		{
			SettleRackMoves();
			racksDressed.BeforeSave(RackThere, DropRackRecord, EmptyRack, TakeOutRack, Clock::now());
			racksDressed.SaveDone();
			ForgetRackMoves();
		}

		// Held as the rack's own script holds it (still, no target, its head too), its activation blocked with no event sent for
		// a press, and what its base came with taken out. Main thread.
		void HoldRack(RE::Actor& a_copy)
		{
			++racksHeld;
			{
				const RackWork ours;
				EmptyNow(a_copy);
			}
			racksDressed.Forget(a_copy.GetFormID());  // bare now: dressed again as a new one is
			const bool shut = Papyrus::CallMethod(&a_copy, "ObjectReference", "BlockActivation", true, true, true);
			const bool still = Papyrus::CallMethod(&a_copy, "Actor", "SetRestrained", true, true);
			const bool ghost = Papyrus::CallMethod(&a_copy, "Actor", "SetGhost", true, true);
			const bool head = Papyrus::CallMethod(&a_copy, "Actor", "SetHeadTracking", true, false);
			REX::INFO("WorkshopSync: copy {:08X}, a friend's armor rack, held still and shut (asked: blocked={} restrained={} ghost={} head={})", a_copy.GetFormID(), shut, still, ghost, head);
		}

		void RackFrame(Clock::time_point a_now)
		{
			if (a_now < nextRackLook) {
				return;
			}
			nextRackLook = a_now + RACK_LOOK_EVERY;
			TellRacks(a_now);
			SettleRackMoves();
			racksDressed.Gone(RackThere, DropRackRecord);
			std::unordered_set<std::uint32_t> racks;
			std::vector<std::pair<Key, Copy>> standing;  // (dressing one may take it off the list)
			for (const auto& [key, copy] : copies) {
				if (!IsRackBase(RE::TESForm::GetFormByID(copy.base))) {
					continue;
				}
				racks.insert(copy.id);
				standing.emplace_back(key, copy);
			}
			bool dressed = false;
			for (const auto& [key, copy] : standing) {
				const auto ref = Live(copy);
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (!actor || actor->IsDeleted() || actor->IsDisabled()) {
					continue;
				}
				const bool shut = ActivationBlocked(actor);
				if (rackHolds.Due(copy.id, { .handle = actor->GetHandle().get_handle(), .drawn = actor->Get3D() != nullptr, .shut = shut }, a_now)) {
					HoldRack(*actor);
					if (rackHolds.LastTry(copy.id)) {
						REX::WARN("WorkshopSync: copy {:08X}, a friend's armor rack, never reads as shut; a press on it still sends its script nothing", copy.id);
					}
					continue;
				}
				dressed |= DressRackCopy(key, copy, *actor, shut, !dressed, a_now);
			}
			rackHolds.Keep([&](std::uint32_t a_id) { return racks.contains(a_id); });
			WatchRacks(std::move(racks));  // last: it takes the list
		}

		// Defined with the built pieces' use below: our player's press on a part a script placed at a copy, taken from the
		// copy's own scripts and asked of the builder's game (BuiltWant::kPart).
		bool TakesPartPress(RE::TESObjectREFR& a_part);

		// The main thread, the frame after: still to be opened (the session, the host's word, our player alive and out of
		// workshop mode), workshop mode opened at the host's settlement.
		void OpenHostBench(std::uint32_t a_bench)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
			if (!player || !bench || bench->IsDeleted() || player->IsDead(false) || !SharedWorkshop::OpensHostBench(BenchUseOf(bench, player))) {
				++benchOpensLate;
				REX::INFO("WorkshopSync: our E at the host's workbench {:08X} is no longer one to open (the session, the host's settlement or workshop mode changed); nothing opened",
					a_bench);
				return;
			}
			if (RefusesOpening(a_bench)) {
				SayStartRefused(a_bench);
				return;
			}
			++benchOpens;
			REX::INFO("WorkshopSync: our E at the host's workbench {:08X}: workshop mode opened at the host's settlement (our game doesn't own it, and still doesn't)", a_bench);
			RE::Workshop::StartWorkshop(bench);
		}

		void SendActivateHook(RE::NiPointer<RE::TESObjectREFR>& a_target, RE::NiPointer<RE::TESObjectREFR>& a_by)
		{
			if (a_target && SharedWorkshop::OpensHostBench(BenchUseOf(a_target.get(), a_by.get()))) {
				// Kept from the scripts: no refusal message, and none of CheckOwnership's own claim. ActivateRef goes on to its
				// blocked test and returns, as vanilla does here; workshop mode opens on the main thread after (never inside
				// ActivateRef, whose lock is held).
				++benchUsesTaken;
				const auto id = a_target->GetFormID();
				MainThread::Post([id] { OpenHostBench(id); });
				return;
			}
			if (a_target && a_by && a_by->IsPlayerRef() && TakesPartPress(*a_target)) {
				return;
			}
			// A friend's armor rack: whatever script is on our copy of it, a press opens nothing (ArmorRacks.h).
			if (a_target && IsRackCopy(*a_target)) {
				rackPressesKept.fetch_add(1);
				return;
			}
			originalSendActivate(a_target, a_by);
		}

		// The workshop key's search: the host's workbench, blocked here only because our game doesn't own the settlement, is
		// answered as not blocked, so the key starts workshop mode there (Workshop::StartWorkshop, as the E above).
		bool NearbyBlockedHook(RE::TESObjectREFR* a_bench)
		{
			const bool blocked = originalNearbyBlocked(a_bench);
			if (!blocked || !a_bench) {
				return blocked;
			}
			auto use = BenchUseOf(a_bench, RE::PlayerCharacter::GetSingleton());
			if (!SharedWorkshop::OpensHostBench(use)) {
				return true;
			}
			++benchKeyOpens;
			return false;
		}
	}

	void InstallBenchUse()
	{
		if (originalSendActivate) {
			return;
		}
		const auto site = HookChain::Site(ACTIVATE_REF.id(), ACTIVATE_REF_EVENT_CALL, SEND_ACTIVATE.address());
		if (!HookChain::Note(HookChain::AtCall(site, SEND_ACTIVATE.address()), "WorkshopSync: ActivateRef's activate event")) {
			REX::WARN("WorkshopSync: ActivateRef ({:X}+{:X}) doesn't send the activate event where 1.11.240 does (another plugin's patch?); not patched, so a friend's E at a workbench of the host's settlement their game doesn't own is refused as in vanilla",
				ACTIVATE_REF.address(), ACTIVATE_REF_EVENT_CALL);
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the workbench activation's hook ({} bytes free); a friend's E at a workbench of the host's settlement their game doesn't own is refused as in vanilla",
				trampoline.free_size());
			return;
		}
		originalSendActivate = reinterpret_cast<SendActivateFn>(trampoline.write_call<5>(site, &SendActivateHook));
		REX::INFO("WorkshopSync: the activate event hooked ({:X}+{:X}): a friend's E at a workbench of the host's settlement opens workshop mode there, their game owning nothing of it",
			ACTIVATE_REF.address(), ACTIVATE_REF_EVENT_CALL);

		const auto keySite = HookChain::Site(FIND_NEARBY_WORKSHOP.id(), FIND_NEARBY_BLOCKED_CALL, IS_ACTIVATION_BLOCKED.address());
		if (!HookChain::Note(HookChain::AtCall(keySite, IS_ACTIVATION_BLOCKED.address()), "WorkshopSync: the workshop key search's IsActivationBlocked")) {
			REX::WARN("WorkshopSync: the workshop key's search ({:X}+{:X}) doesn't ask IsActivationBlocked where 1.11.240 does (another plugin's patch?); not patched, so the workshop key at the host's settlement is refused as in vanilla (E still opens it)",
				FIND_NEARBY_WORKSHOP.address(), FIND_NEARBY_BLOCKED_CALL);
			return;
		}
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the workshop key's hook ({} bytes free); the workshop key at the host's settlement is refused as in vanilla (E still opens it)",
				trampoline.free_size());
			return;
		}
		originalNearbyBlocked = reinterpret_cast<BlockedFn>(trampoline.write_call<5>(keySite, &NearbyBlockedHook));
		REX::INFO("WorkshopSync: the workshop key's search hooked ({:X}+{:X}): it opens workshop mode at the host's settlement too", FIND_NEARBY_WORKSHOP.address(),
			FIND_NEARBY_BLOCKED_CALL);
	}

	void InstallBenchDoor()
	{
		if (originalStartWorkshop) {
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the workshop start's hook ({} bytes free); a friend the host doesn't let build can still open workshop mode where their own game allows it", trampoline.free_size());
			return;
		}
		// The call and the jump share the hook and its stub, and so one original (HookChain::Pick); each is whole on its own.
		const auto                                       start = START_WORKSHOP.address();
		std::array<HookChain::Found, START_SITES.size()> found{};
		std::array<std::uintptr_t, START_SITES.size()>   at{};
		for (std::size_t i = 0; i < START_SITES.size(); ++i) {
			at[i] = HookChain::Site(START_SITES[i].function.id(), START_SITES[i].offset, start, START_SITES[i].jump ? HookChain::Branch::kJump : HookChain::Branch::kCall);
			found[i] = START_SITES[i].jump ? HookChain::AtJump(at[i], start) : HookChain::AtCall(at[i], start);
		}
		const auto pick = HookChain::Pick(found, start);
		if (pick) {
			originalStartWorkshop = reinterpret_cast<StartWorkshopFn>(*pick);  // set before the first patch, so the hook never finds none
		}
		for (std::size_t i = 0; i < START_SITES.size(); ++i) {
			const auto& site = START_SITES[i];
			if (!HookChain::Joins(found[i], pick)) {
				REX::WARN("WorkshopSync: the workshop start at +{:X} is not the {} 1.11.240 has there (another plugin's patch?); left alone, so a friend the host doesn't let build can open workshop mode that way",
					site.function.offset() + site.offset, site.jump ? "jump" : "call");
				continue;
			}
			HookChain::Note(found[i], std::format("WorkshopSync: the workshop start at +{:X}", site.function.offset() + site.offset));
			if (site.jump) {
				trampoline.write_jmp<5>(at[i], &StartWorkshopHook);
			} else {
				trampoline.write_call<5>(at[i], &StartWorkshopHook);
			}
			++startSitesHooked;
		}
		REX::INFO("WorkshopSync: the workshop's start hooked at {} of its {} places: shut at the host's settlements for a friend the host doesn't let build", startSitesHooked, START_SITES.size());
	}

	namespace
	{
		// The console's ScrapAll: its command table entry (+2F03FA0) names its execute, +5FA9A0 (ID 2205648), which runs
		// +37D070 (ID 2194876): the nearest workbench made current, and every scrappable reference in the loaded cells scrapped
		// (Workshop::ScrapReference, +393F30) or stored (Workshop::DestroyItem, +393220), none of it through workshop mode's
		// keys, so none of our scrap or store hooks hears it. On a friend's game in a session it would scrap or store every copy
		// of the host's pieces there, in that game alone (SharedWorkshop::RefusesScrapAll): refused there, said in the console
		// and the log. The command's execute pointer is swapped for ours, as the table holds it.
		constexpr REL::ID SCRAP_ALL_EXECUTE{ 2205648 };

		RE::SCRIPT_FUNCTION::ExecuteFunction_t* originalScrapAll = nullptr;

		bool ScrapAllHook(const RE::SCRIPT_PARAMETER* a_parameters, const char* a_compiledParams, RE::TESObjectREFR* a_refObject, RE::TESObjectREFR* a_container,
			RE::Script* a_script, RE::ScriptLocals* a_scriptLocals, float& a_returnValue, std::uint32_t& a_offset)
		{
			// Console commands run on the main thread, where hosting is set (SharedFrame).
			if (SharedWorkshop::RefusesScrapAll(HostRules::InSession(), hosting)) {
				scrapAllRefused.fetch_add(1);
				REX::INFO("WorkshopSync: the console's ScrapAll refused: in a session on a friend's game it would scrap or store the copies of the host's pieces here alone");
				if (const auto console = RE::ConsoleLog::GetSingleton()) {
					console->AddString("ScrapAll is off in a multiplayer session on a friend's game: it would scrap the host's pieces in this game only.\n");
				}
				return true;
			}
			scrapAllRun.fetch_add(1);
			return originalScrapAll(a_parameters, a_compiledParams, a_refObject, a_container, a_script, a_scriptLocals, a_returnValue, a_offset);
		}
	}

	void InstallScrapAll()
	{
		if (originalScrapAll) {
			return;
		}
		const auto command = RE::SCRIPT_FUNCTION::LocateConsoleCommand("ScrapAll");
		if (!command) {
			REX::WARN("WorkshopSync: the console's ScrapAll not found; not watched, so in a session on a friend's game it would scrap the host's pieces there");
			return;
		}
		// The game's execute, or another plugin's in its place (ours then calls it). A command table entry is called whole.
		const auto current = reinterpret_cast<std::uintptr_t>(command->executeFunction);
		if (!HookChain::Note(HookChain::AtSlot(current, SCRAP_ALL_EXECUTE.address()), "WorkshopSync: the console's ScrapAll")) {
			REX::WARN("WorkshopSync: the console's ScrapAll runs {:X}, not 1.11.240's {:X} (another plugin's patch?); not watched, so in a session on a friend's game it would scrap the host's pieces there",
				current, SCRAP_ALL_EXECUTE.address());
			return;
		}
		originalScrapAll = command->executeFunction;
		REL::WriteSafeData(reinterpret_cast<std::uintptr_t>(&command->executeFunction), reinterpret_cast<std::uintptr_t>(&ScrapAllHook));
		REX::INFO("WorkshopSync: the console's ScrapAll watched ({:X}): refused in a session on a friend's game", current);
	}

	std::string DescribeBenchUse()
	{
		return std::format("benchUse: hook={} keyHook={} taken={} opened={} late={} keyOpened={} | door: hooks={} mayBuild={} refused={} left={}", originalSendActivate != nullptr, originalNearbyBlocked != nullptr,
			benchUsesTaken.load(), benchOpens, benchOpensLate, benchKeyOpens.load(), startSitesHooked, mayBuild.load(), startsRefused.load(), doorExits);
	}

	void InstallCrafting()
	{
		if (originalGetWorkshop) {
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the crafting menus' hook ({} bytes free); a friend's crafting station reads only our player's things", trampoline.free_size());
			return;
		}
		const auto site = HookChain::Site(WORKBENCH_GATHER.id(), CraftingWorkshop::GET_WORKSHOP_CALL, GET_WORKSHOP.address());
		if (!HookChain::Note(HookChain::AtCall(site, GET_WORKSHOP.address()), "WorkshopSync: the crafting menus' GetWorkshop")) {
			REX::WARN("WorkshopSync: the crafting menus' gather doesn't ask Workshop::GetWorkshop where 1.11.240 does (another plugin's patch?); a friend's crafting station reads only "
					  "our player's things");
			return;
		}
		originalGetWorkshop = reinterpret_cast<GetWorkshopFn>(trampoline.write_call<5>(site, &CraftingWorkshopHook));
		REX::INFO("WorkshopSync: crafting menus hooked (gather {:X}+{:X}): a friend's station copied here reads our workbench", WORKBENCH_GATHER.address(),
			CraftingWorkshop::GET_WORKSHOP_CALL);
		// The same question for the station a power armor frame is linked to, the menu's workbench there being the frame.
		const auto linked = HookChain::Site(WORKBENCH_GATHER.id(), CraftingWorkshop::GET_LINKED_WORKSHOP_CALL, GET_WORKSHOP.address());
		if (trampoline.free_size() < CALL_STUB || !HookChain::Note(HookChain::AtCall(linked, GET_WORKSHOP.address()), "WorkshopSync: the power armor menu's GetWorkshop")) {
			REX::WARN("WorkshopSync: the power armor menu's question of a settlement isn't hooked; a friend's power armor station reads only our player's things");
			return;
		}
		trampoline.write_call<5>(linked, &CraftingWorkshopHook);
		REX::INFO("WorkshopSync: the power armor menu hooked (gather {:X}+{:X}): a frame at a friend's station copied here reads our workbench", WORKBENCH_GATHER.address(),
			CraftingWorkshop::GET_LINKED_WORKSHOP_CALL);
	}

	// ---- Using what someone built (BuiltUse.h) --------------------------------------------------------------------------
	//
	// Our player's E on a copy reaches the copy's builder's game, which presses its own piece, and our own switches' and
	// built doors' open state reaches the others' copies. The game's own functions, read in 1.11.240's code:
	namespace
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

		void ForgetStatesOf(const Key& a_key) { WorkshopApply::ForgetStates(a_key, mirror, damageMirror, animMirror, usedMirror); }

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

			// Plays its animation and sets its flag, and sends no event: no grid moves (+305A90, ID 2192798).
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
		}
	}

	namespace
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
		}
		usedStatesReceived += static_cast<std::uint32_t>(a_states.entries.size());
	}

	std::string DescribeBuiltUse()
	{
		return std::format("builtUse: presses sent={} local={} unread={} | friends' presses pressed={} set={} radios={} already={} refused={} | states tracked={} sent={} received={} "
						   "mirrored={} set={} dropped={}",
			pressesSent, pressesLocal, pressesUnread, replaysPressed, replaysToggled, radiosSet, replaysAlready, replaysRefused, usedReporter.Size(), usedStatesSent, usedStatesReceived,
			usedMirror.Size(), usedMirror.SetTotal(), usedMirror.Dropped()) +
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

	void Install()
	{
		if (installed) {
			return;
		}
		installed = true;
		if (!Available()) {
			return;
		}
		if (const auto source = RE::TESActivateEvent::GetEventSource()) {
			source->RegisterSink(&useWatcher);
		}
		RE::Workshop::RegisterForItemPlaced(&placedSink);
		RE::Workshop::RegisterForItemMoved(&movedSink);
		RE::Workshop::RegisterForItemDestroyed(&destroyedSink);
		REX::INFO("WorkshopSync: watching workshop placements");
	}

	namespace
	{
		// The host's scraps of pieces our player held in workshop mode, put down since: in line again.
		void RetryPutDown()
		{
			for (const auto id : scrapsHeld.PutDown([](std::uint32_t a_ref) {
					 const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
					 return ref && Held(*ref);
				 })) {
				inbox.Retry(inbox.Pending().For(id));
			}
		}
	}

	void Frame(bool a_host)
	{
		if (!Available()) {
			return;
		}
		const auto now = Clock::now();
		const bool shares = BuiltWalk::Shares(a_host, HostRules::Get()) || RunsAny();
		++frameNumber;  // what the grids name is read again (GridNamed)
		SweepGraveyard(now);
		SampleEditors(now);
		if (WorkshopCleared::TakeLookAgain(ClearedWorkshop())) {
			lookAgain = true;
			nextCellLook = {};
		}
		if (now >= nextCellLook) {
			nextCellLook = now + CELL_LOOK_INTERVAL;
			std::vector<WorkshopCells::Where> attachedNow;
			const auto                        attachedBefore = attachedCells;
			const auto                        fresh = NewlyAttachedCells(&attachedNow);
			if (attachedCells != attachedBefore) {
				compare.Drop();  // an area comes or goes
			}
			{
				std::scoped_lock a{ auditLock };
				cellAges.Update(attachedNow, auditClock);  // how long each has been, for the audit (AuditEngine)
			}
			// The host's world is the session's: a friend's save may have scrapped other things, and those stay theirs, but for
			// a settlement the friend's own game runs (WalkEngine::Report).
			const bool walksScraps = a_host || RunsAny();
			if (walksScraps) {
				QueueWalks(fresh);
			}
			// What our player built before the session: the host's always, a guest's only if the host's rules share it
			// (bShareGuestBuilds), which the host may turn on and off as the session runs, or at a settlement our game runs
			// (SharesBuiltAt, by the piece's workbench).
			std::vector<std::uint32_t> freshIds;
			for (const auto& cell : fresh) {
				freshIds.push_back(cell.id);
			}
			const bool again = std::exchange(lookAgain, false);
			if (again) {
				builtWorld = 0;  // ...and the worldspace's persistent cell
				if (walksScraps) {
					for (const auto cell : attachedCells) {
						if (std::ranges::find(freshIds, cell) == freshIds.end()) {
							walk.QueueCell(cell);
						}
					}
				}
			}
			const auto toLook = builtWalk.CellsToLook(shares, freshIds, attachedCells, again);
			if (shares) {
				OfferAndReportBuilt(toLook);
			}
			NoteBenches(fresh);
			for (const auto& cell : fresh) {
				TryPendingNear(cell.where);
				TryPendingScrapsIn(cell.id);
			}
			if (!fresh.empty()) {
				EngineWorld world;
				inbox.Retry(WorkshopApply::FoundSomewhere(world, inbox));  // their workbench may have come with one of them
			}
			LookAtBuried(now, !fresh.empty());  // a cell just loaded may have made a buried one again
		}
		if (now >= nextCopyLook) {
			nextCopyLook = now + COPY_LOOK_EVERY;
			for (const auto& [key, copy] : copies) {
				Live(copy);  // its new handle taken as its cell loads again, and one our game deleted noted (CopyIds.h)
			}
		}
		RetryPutDown();
		const auto applyStart = Clock::now();
		if (inbox.Drain(WorkshopInbox::APPLY_PER_FRAME, WorkshopInbox::APPLY_TIME_PER_FRAME, [] { return Clock::now(); }, ApplyNow) > 0) {
			applyUsMax = (std::max)(applyUsMax, std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - applyStart).count());
		}
		// In a session the session's reports find the copies a save held (FindExisting) and the book settles each as the session
		// keeps it; one that no report claimed once the session's building has come in is a piece the host has scrapped or moved
		// since that save, and goes (SavedCopies::SessionMayClaim), but never before the cell look has let in what waits for its
		// cell, nor while a report still waits near it (SavedCopies::Claimable): what our player kept in it would go to their pockets.
		LookAtSavedCopies(now, SavedCopies::SessionMayClaim(inbox.Queued(), now - Clock::time_point{ Clock::duration{ claimInputAt.load() } }), true);
		if (a_host || RunsAny()) {
			WalkAndSend(now, a_host);
		}
		if (const auto clearedNews = WorkshopCleared::Next()) {
			PushShared(Protocol::Encode(*clearedNews));
		}
		CompareFrame(now, a_host);
		if (shares) {
			BuiltEngine engine;
			builtWalk.ReportSome(engine);
		}
		CheckSettled(now);
		ReportMovedWires(now);
		DrawShapedWires(now);
		SharedFrame(now, a_host);
		DoorFrame(now);
		RackFrame(now);
		PutAwayFrame(now);
		WorkshopCleared::Frame(ClearedWorkshop());
		SettlersAwayFrame(now);
		PowerFrame(now);
		BuiltUseFrame(now);
		DamageFrame(now);
		ResourceFrame(now);
		AuditFrame(now);
		WaitingFrame(now);
		NumbersFrame(now, a_host);
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing(bool a_sending)
	{
		std::vector<Outgoing> taken;
		{
			std::scoped_lock l{ outLock };
			const auto now = Clock::now();
			taken = a_sending ? outgoing.TakeDue(now) : outgoing.TakeAll();
			for (const auto& out : taken) {
				if (out.report && a_sending) {
					resends.Sent(*out.report, now);
				} else if (out.report && inSession) {
					resends.Keep(*out.report);  // made while the link is down
				}
			}
			if (outgoing.Empty()) {
				droppedWarned = false;
			}
		}
		std::vector<std::vector<std::uint8_t>> packets;
		for (auto& out : taken) {
			if (a_sending) {
				packets.push_back(std::move(out.packet));
			} else if (out.worldScrap != 0) {
				sentScraps.Forget(out.worldScrap);
			}
		}
		return packets;
	}

	std::vector<std::vector<std::uint8_t>> TakeFromWorldBefore(bool a_sameWorld)
	{
		SendPacer::Queue<Outgoing>::Fenced taken;
		std::size_t                        after = 0;
		{
			std::scoped_lock l{ outLock };
			if (a_sameWorld) {
				// The loaded world is the one the server tags our reports with already: after the request they get the same
				// character, so they wait their turn, none dropped.
				if (outgoing.BeforeFence() != 0) {
					REX::INFO("WorkshopSync: load: {} reports from before it wait their turn (the same world)", outgoing.BeforeFence());
				}
				outgoing.Unfence();
				return {};
			}
			taken = outgoing.TakeFenced(Clock::now());
			after = outgoing.Size();
			if (outgoing.Empty()) {
				droppedWarned = false;
			}
		}
		std::vector<std::vector<std::uint8_t>> packets;
		for (auto& out : taken.due) {
			packets.push_back(std::move(out.packet));
		}
		for (const auto& out : taken.late) {
			if (out.worldScrap != 0) {
				sentScraps.Forget(out.worldScrap);  // found again by the walk, if the loaded world has it scrapped too
			}
		}
		if (!taken.due.empty() || !taken.late.empty()) {
			REX::INFO("WorkshopSync: load: {} reports from the world before sent ahead of the request for the session's changes, {} dropped (more than may go at once); {} "
					  "of the loaded world's wait",
				taken.due.size(), taken.late.size(), after);
		}
		if (!taken.late.empty()) {
			std::scoped_lock l{ outLock };
			dropped += static_cast<std::uint32_t>(taken.late.size());
		}
		return packets;
	}

	void OnCaughtUp() { catchUp.Told(); }

	void Apply(const Protocol::WorkshopItem& a_item, bool a_live)
	{
		if (!Available()) {
			return;
		}
		const auto now = Clock::now();
		claimInputAt.store(now.time_since_epoch().count());
		catchUp.Item(now);
		// A piece our player moved or scrapped as the link failed: what we knew of it already is older than ours, and anyone's
		// word since is newer.
		const auto known = sessionWords.Of(a_item.playerId, a_item.refId);
		sessionWords.Note(a_item);
		WorkshopResend::Newer newer;
		{
			std::scoped_lock l{ outLock };
			newer = resends.Arrived(a_item, known, ourId);
		}
		if (newer == WorkshopResend::Newer::kOurs) {
			REX::INFO("WorkshopSync: player {}'s word on {:08X} is older than our player's, made as the link failed: not taken, ours goes to them", a_item.playerId, a_item.refId);
			return;
		}
		if (newer == WorkshopResend::Newer::kTheirs) {
			++editsOvertaken;
			REX::INFO("WorkshopSync: player {} changed {:08X} while our link was down: theirs stands, ours is not sent", a_item.playerId, a_item.refId);
			std::scoped_lock l{ settleLock };
			settle.Forget(a_item.refId);  // or our look at where ours went would report it there after all
		}
		NoteWorldEdit(a_item, a_live);
		inbox.Arrive({ a_item.playerId, a_item.refId }, a_item);
	}

	void AuditOwn(const std::vector<Protocol::WorkshopItem>& a_items)
	{
		std::scoped_lock l{ auditLock };
		TakeReported();  // what we reported before this packet came goes first, as when Push told the audit at once
		audit.Add(a_items);
		REX::DEBUG("WorkshopSync: the session keeps {} more pieces as ours; {} to look for in our world", a_items.size(), audit.Waiting());
	}

	void EmptyAsBuilt(RE::TESObjectREFR& a_ref)
	{
		if (ComesStocked(a_ref.GetObjectReference())) {
			const auto stacks = EmptyNow(a_ref);
			REX::INFO("WorkshopSync: {:08X}, made by the dev command, came with {} stacks in it: emptied, as the workshop builds it", a_ref.GetFormID(), stacks);
		}
	}

	void Report(RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_workshop, std::uint8_t a_op)
	{
		if (!Available()) {
			return;
		}
		// Under the shared workshop's rule a placed piece goes the way workshop mode's own goes: asked of the host (wsreport
		// place is the rig's stand-in for a build).
		if (a_op == Protocol::WorkshopOp::kPlaced && HandOver(a_ref, a_workshop)) {
			return;
		}
		ReportRef(a_ref, a_workshop, a_op);
	}

	std::optional<std::string> RequestWireForDev(RE::TESObjectREFR* a_from, RE::TESObjectREFR* a_to)
	{
		if (!HandsOver() || !a_from || !a_to) {
			return std::nullopt;
		}
		std::uint32_t benchId = 0;
		{
			std::scoped_lock l{ copyIdsLock };
			benchId = copyBenches.Of(a_from->GetFormID());
			if (benchId == 0) {
				benchId = copyBenches.Of(a_to->GetFormID());  // from a piece the plugins placed to a copy
			}
		}
		const auto from = EndKeyOf(a_from->GetFormID(), benchId);
		const auto to = EndKeyOf(a_to->GetFormID(), benchId);
		if (SharedWorkshop::KindOfWire(WireEndOf(a_from->GetFormID(), benchId), WireEndOf(a_to->GetFormID(), benchId), from && to && from->first == to->first && from->first == hostId.load()) !=
			SharedWorkshop::WireKind::kRequest) {
			return std::nullopt;
		}
		if (benchId == 0 || taught.IsNotOwned(benchId)) {
			return std::format("error: the copies' workbench {:08X} is none the host owns", benchId);
		}
		const auto seq = requests.Open(Protocol::WorkshopRequestOp::kWire, 0, benchId, Clock::now());
		if (!seq) {
			return std::string{ "error: too many requests wait" };
		}
		Protocol::WorkshopRequest request;
		request.seq = *seq;
		request.op = Protocol::WorkshopRequestOp::kWire;
		request.workshop = benchId;
		request.wireFrom = from->second;
		request.wireTo = to->second;
		PushShared(request);
		requests.Asked(*seq, request);
		++wiresAsked;
		return std::format("requested seq={} wire between player {}'s {:08X} and {:08X} at workbench {:08X}", *seq, from->first, from->second, to->second, benchId);
	}

	bool ShapeWireForDev(RE::TESObjectREFR& a_wire, RE::TESObjectREFR& a_from, RE::TESObjectREFR& a_to)
	{
		return ShapeBetweenEnds(a_wire, a_from, a_to);
	}

	std::string GatherAtRadiatorsForDev(RE::TESObjectREFR& a_from, RE::TESObjectREFR& a_to, RE::TESObjectREFR& a_bench)
	{
		const auto data = WorkshopDataOf(&a_bench);
		if (!data) {
			return "no workshop data";
		}
		BenchScope  bench{ a_bench };
		std::string log;
		for (const auto end : { &a_from, &a_to }) {
			if (auto done = GatherAtRadiator(*end, *data); !done.empty()) {
				log += (log.empty() ? "" : " ") + done;
			}
		}
		gridNamedFrame = ~0ull;
		return log.empty() ? "no radiator end" : log;
	}

	void Reset()
	{
		UndressRacks();
		racksHeard.Clear();
		EngineWorld world;
		const auto  had = copies.size();
		const auto  waitedBefore = graveyard.size();
		WorkshopApply::RemoveAll(world, copies, twins, inbox);
		if (had > 0 || !graveyard.empty()) {
			const auto unloaded = std::ranges::count_if(graveyard, [](const Copy& a_copy) { return !a_copy.ref.get(); });
			REX::INFO("WorkshopSync: leaving: {} copies removed; {} wait to be deleted ({} already waited), {} of them until their cell loads", had, graveyard.size(),
				waitedBefore, unloaded);
		}
		ForgetAllCopies();
		ClearWalk();
		showsLogged = 0;  // the next session logs its first shows too
		graphsTold.Clear();
		scrapsDeferred.clear();
		scrapsHeld.Clear();
		unbuiltWires.clear();
		{
			std::scoped_lock w{ wireChecksLock };
			wireChecks.clear();
		}
		{
			std::scoped_lock s{ settleLock };
			settle.Clear();
		}
		{
			std::scoped_lock p{ actorPiecesLock };
			actorPieces.clear();
		}
		sentScraps.Clear();
		ClearAudit();
		editorTrail.Clear();
		editorSampleAt = {};
		liveEdits.clear();
		refusedLive.clear();
		reporter.Clear();
		mirror.Clear();
		placedPieces.Clear();
		{
			std::scoped_lock l{ litLock };
			placedOn.clear();
		}
		usedReporter.Clear();
		animReporter.Clear();
		usedMirror.Clear();
		animMirror.Clear();
		{
			std::scoped_lock l{ pressLock };
			pressInbox.clear();
		}
		// The host's settlement figures were the session's: our workshop bar shows our own world's again.
		numbersReporter.Forget();
		numbersAnnouncer = {};
		numbersServed = false;
		{
			std::scoped_lock n{ numbersLock };
			numbersHeard.Clear();
			numbersLeftOut = 0;
		}
		damageReporter.Clear();
		damageMirror.Clear();
		rackReporter.Clear();
		copiesLost.clear();
		TakeResourcesOff("leaving");
		resources.Clear();
		theirResources.Clear();
		friendsWorth.clear();
		artillerySeen.clear();
		keptTied.Clear();
		powerBenches.clear();
		benchWorld = 0;
		ResetShared();
		catchUp.Clear();
		const auto       now = Clock::now();
		std::scoped_lock l{ outLock };
		if (inSession) {
			// The link failed (leaving for good goes on to OnSessionLeft): what it may have lost is kept, and what still waited.
			if (!lostAt) {
				lostAt = now;
			}
			resends.LinkLost(now);
			for (const auto& out : outgoing.TakeAll()) {
				if (out.report) {
					resends.Keep(*out.report);
				}
			}
			if (resends.Kept() > 0) {
				REX::INFO("WorkshopSync: the link went: {} moves and scraps of ours kept, sent again once the session's building is here", resends.Kept());
			}
		}
		outgoing.Clear();
	}

	void OnSessionLeft()
	{
		LeaveShared();
		sessionWords.Clear();
		lostAt.reset();
		std::scoped_lock l{ outLock };
		resends.Clear();
		inSession = false;
	}

	void Sweep()
	{
		{
			std::scoped_lock a{ auditLock };
			TakeReported();  // out of a session too, so what we report while playing alone never fills the inbox
		}
		const auto now = Clock::now();
		HushStrays(now);  // a copy the save holds that no session keeps is shown unpowered, with or without a session
		LookAtBuried(now, false);  // what the session buried stays buried after it, in the player's own game
		LookAtSavedCopies(now, false, false);  // the copies a save held, removed as their cells load: no session keeps them
		if (graveyard.empty()) {
			return;
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->GetParentCell() || Hud::LoadingScreenUp()) {
			return;  // in the world, not between worlds (a load lets the graveyard go)
		}
		SweepGraveyard(now);
	}

	void BeforeLoad()
	{
		++loadGeneration;  // posted workshop work from before the load is dropped
		// Friends' pieces off the workbenches of the world going: the load sets them as its save has them, and should it not
		// (or should the load fail), nothing of ours is left on them. None go on again until the new world's clear
		// (Applier::BeforeLoad, OnGameLoaded): a load longer than the save/load hold's limit lets frames run before it.
		{
			SeeMainMenu();  // a load from the main menu: what the world before's workbenches no longer hold isn't taken off
			BenchEngine benches;
			if (const auto off = onBenches.BeforeLoad(benches); off > 0) {
				REX::INFO("WorkshopSync: loading: {} values of friends' pieces taken off our workbenches", off);
			}
			NoteResourcesOn();
		}
		ForgetOwnPieces("loading");
		buriedBook.Clear();  // the world going: none of its ids is looked up again (a long load lets frames run)
		racksDressed.Clear();
		ForgetRackMoves();
		std::scoped_lock l{ litLock };
		litCopies.clear();
	}

	void OnGameLoaded(bool a_newGame)
	{
		++loadGeneration;  // ...and from before a new game, or posted during the load
		claimInputAt.store(Clock::now().time_since_epoch().count());  // the server sends the session's building again after a load
		// The copies' handles name other things now, or nothing (see RemotePlayers::OnGameLoaded): they are
		// let go unread. The copies the save holds are found again, at their spots, when the server sends
		// the session's building again after the load (FindExisting); one it had removed since the save
		// stays. What waits in line, or for its cell, is reports, not handles, and stays.
		// Our reports still in line are the world before's: they go ahead of the load's request for the session's changes
		// (TakeFromWorldBefore), never after it, where the server would take them for the loaded world's. Fenced first, so
		// what this load reports below (our power, sent again) waits behind the request.
		{
			std::scoped_lock l{ outLock };
			outgoing.Fence();
			resends.Clear();  // moves and scraps of the world before
		}
		REX::INFO("WorkshopSync: load: forgot {} copies, {} in the graveyard", copies.size(), graveyard.size());
		// The copies the loaded save holds, as its record names them (a new game: none): removed as their cells load while no
		// session keeps them (LookAtSavedCopies).
		{
			std::vector<SavedCopies::Entry> read;
			{
				std::scoped_lock l{ savedCopiesLock };
				read.swap(savedCopiesRead);
			}
			if (a_newGame) {
				read.clear();
			}
			savedCopies.Load(std::move(read));
			nextSavedCopiesLook = {};
			if (!savedCopies.Empty()) {
				REX::INFO("WorkshopSync: load: the save's record names {} copies of friends' pieces it may hold; each goes as its cell loads, out of a session", savedCopies.Size());
			}
		}
		ForgetShared();  // what waited for the host's answer, or for its 3D, was the old world's
		copies.clear();
		strays.Clear();  // the loaded world's are looked for afresh
		copyParts.Clear();
		twins.clear();  // the session's building sent again twins them again with the copies found
		graveyard.Clear();
		unbuiltWires.clear();
		buriedBook.Clear();  // the ids name the loaded game's references now (SaveGuard forgets its list at the load too)
		buriedSaid = 0;
		ForgetAllCopies();
		ClearWalk();
		ClearAudit();  // the server sends what it keeps as ours again after the load, to be looked for in this world
		// Our pieces are sent again (the load may have set them otherwise), and friends' are shown again on the copies
		// found or made after the load. The workbenches are looked for again.
		reporter.SendAll();
		mirror.Invalidate();
		placedPieces.Invalidate();
		usedReporter.SendAll();
		animReporter.SendAll();
		usedMirror.Invalidate();
		animMirror.Invalidate();
		damageReporter.SendAll();
		rackReporter.Clear();  // the loaded world's racks are read anew
		racksDressed.Clear();  // the save held none dressed, and the numbers name other things now
		ForgetRackMoves();
		damageMirror.Invalidate();
		copiesLost.clear();
		graphsTold.Clear();  // the copies' graphs are made anew, and an address may come back for another
		powerBenches.clear();
		benchWorld = 0;
		// The workbenches are the save's (or the new game's) now, which hold none of friends' pieces (BeforeSave took them
		// off): what we had put on the old world's is forgotten, and theirs go on again as their copies are found. One clear
		// for each, never both, and neither takes off more than the workbench holds (ResourceMirror::TakeOffHeld), so none
		// leaves a value the save didn't hold:
		// - a load took it all off before (BeforeLoad), and what that couldn't reach was the old world's: nothing is taken
		//   off for it, only what the save's record says it held (a hush that failed);
		// - a new game from the main menu has no such word, so what is still on a workbench of the same ID is taken off
		//   (Applier::ForgetWorld), and no save's record is read.
		ClearResourcesForNewWorld(a_newGame);
		// Our own pieces tracked were the world before's: a friend's game is told they count for nothing, and those this world
		// has are found and sent again (a load in session, a death's reload, a new game; BeforeLoad did it for a load).
		ForgetOwnPieces(a_newGame ? "a new game" : "a load");
		// The host's game: the loaded world's settlements may be others, or count otherwise: "forget them all", then each again.
		// A friend's game keeps what it heard: the host's world didn't load.
		numbersReporter.Forget();
	}

	void AfterLoadWork(bool a_newGame)
	{
		if (!onBenches.Loading()) {
			return;  // OnGameLoaded did the clear (or no load set the block)
		}
		// The load is over (this runs from its end's message), and nothing went on since its start (the block): the clear
		// OnGameLoaded would have done, done now. Without it the block would last until the next load or new game.
		REX::WARN("WorkshopSync: the load's work didn't run; the new world's clear of friends' pieces' worth done now, and their block lifted");
		ClearResourcesForNewWorld(a_newGame);
	}

	void OnWorldGone()
	{
		ClearAudit();
		ForgetShared();
		copies.clear();
		strays.Clear();
		twins.clear();
		graveyard.Clear();
		unbuiltWires.clear();
		reporter.Clear();
		mirror.Invalidate();
		placedPieces.Invalidate();
		damageReporter.Clear();
		usedReporter.Clear();
		animReporter.Clear();
		usedMirror.Invalidate();
		animMirror.Invalidate();
		damageMirror.Invalidate();
		copiesLost.clear();
		graphsTold.Clear();  // the copies' graphs are made anew, and an address may come back for another
		powerBenches.clear();
		benchWorld = 0;
		ForgetAllCopies();
		resources.Clear();  // the world loaded is no session's (its workbenches hold none of ours: OnGameLoaded forgot them)
	}

	void ApplyPower(const Protocol::PowerStates& a_power)
	{
		if (!Available()) {
			return;
		}
		const bool hosts = HostsReport(a_power.playerId);
		for (const auto& entry : a_power.entries) {
			if (Protocol::IsRuntimeRef(entry.refId)) {
				mirror.Set(a_power.playerId, entry);
			} else if (hosts && placedPieces.Set(entry)) {
				std::scoped_lock l{ litLock };
				if (entry.powered) {
					placedOn.insert(entry.refId);
				} else {
					placedOn.erase(entry.refId);
				}
			}
		}
		powerReceived += static_cast<std::uint32_t>(a_power.entries.size());
	}

	void ApplyDamage(const Protocol::PieceDamages& a_damage)
	{
		for (const auto& entry : a_damage.entries) {
			damageMirror.Set(a_damage.playerId, entry);
		}
		damageReceived += static_cast<std::uint32_t>(a_damage.entries.size());
	}

	void ApplyRackGear(const Protocol::RackGears& a_gear, std::uint32_t a_us)
	{
		for (const auto& entry : a_gear.entries) {
			const auto copy = copies.find({ a_gear.playerId, entry.refId });
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(entry.refId);
			const bool ourRack = rackReporter.Has(entry.refId) || (ref && !IsCopy(ref) && ref->As<RE::Actor>() && IsWorkshopObject(ref));
			const auto heard = racksHeard.Set(a_us, a_gear.playerId, entry, ourRack, copy != copies.end() && IsRackBase(RE::TESForm::GetFormByID(copy->second.base)));
			if (heard == RackGearShare::Hear::kOurs && rackGearRefused++ < 8) {
				REX::WARN("WorkshopSync: player {} says what armor rack {:08X} wears, which is one this game built (or our own number): not taken", a_gear.playerId, entry.refId);
			}
		}
	}

	bool OnRackMoved(std::uint32_t a_from, std::uint32_t a_to, std::uint32_t a_item, std::int32_t a_count, std::uint32_t a_ref)
	{
		if (rackWork > 0) {
			return true;
		}
		if (racksWatched.load() == 0) {
			return false;
		}
		std::scoped_lock l{ rackMovesLock };
		return rackMoves.Note(a_from, a_to, a_item, a_count, a_ref);
	}

	void BeforeSaveRacks()
	{
		SettleRackMoves();
		const auto saved = racksDressed.BeforeSave(RackThere, DropRackRecord, EmptyRack, TakeOutRack, Clock::now());
		if (saved.emptied + saved.takenOut + saved.dropped > 0) {
			REX::INFO("WorkshopSync: the save holds no friend's armor rack dressed: {} emptied, {} taken away, {} unloaded ones' records dropped", saved.emptied, saved.takenOut, saved.dropped);
		}
	}

	void SetDamageMirrorForDev(bool a_on)
	{
		damageMirrorOn = a_on;
		if (a_on) {
			damageMirror.Invalidate();
		}
	}

	std::string WreckForDev(RE::TESObjectREFR* a_ref)
	{
		if (!a_ref) {
			return "error: no such reference";
		}
		if (!OwnPiece(*a_ref, true)) {
			return "error: not a piece we built at a workbench";
		}
		const auto turret = TurretOf(*a_ref);
		if (turret ? !TakeTurretDown(*turret) : !Destructibles::WreckPiece(a_ref, 0.0f, true)) {
			return "rejected";
		}
		damageReporter.Track(a_ref->GetFormID());
		return DescribeDamageOf(a_ref);
	}

	void SetRepairsForDev(bool a_on)
	{
		repairsOn = a_on;
	}

	std::string RepairCostForDev(RE::TESObjectREFR* a_ref)
	{
		if (!a_ref) {
			return "error: no such reference";
		}
		const auto bench = OwnPiece(*a_ref, true) ? BenchOf(*a_ref) : nullptr;
		if (!bench) {
			return "error: not a piece we built at a workbench";
		}
		const auto recipe = RecipeOf(*a_ref);
		if (!recipe) {
			return std::format("piece={:08X} bench={:08X} recipe=none", a_ref->GetFormID(), bench->GetFormID());
		}
		const auto  bill = BillOf(*recipe, *bench);
		std::string cost;
		for (const auto& line : bill.cost) {
			// The item a test puts in the workbench to pay the line: the component's loose item, or the thing itself.
			const auto loose = bill.looseOf.find(line.form);
			cost += std::format("{}{}x{:08X}/{:08X}", cost.empty() ? "" : ",", line.count, line.form, loose != bill.looseOf.end() && loose->second != 0 ? loose->second : line.form);
		}
		return std::format("piece={:08X} bench={:08X} recipe={:08X} mult={:.3f} needsRepair={} lines={} payable={} cost={}", a_ref->GetFormID(), bench->GetFormID(),
			recipe->GetFormID(), RepairMult(), NeedsRepair(*a_ref) ? 1 : 0, bill.cost.size(), bill.payment ? 1 : 0, cost.empty() ? std::string{ "none" } : cost);
	}

	std::string DescribeDamage()
	{
		return std::format("workshop damage: mirror={} tracked={} sent={} received={} mirrored={} wrecked={} mended={} failed={} capped={} deferred={} back={} lost={} dropped={} repairs={} repairsAsked={} repairsNotAsked={} repairsServed={} repairsUnpaid={} repairsRefunded={}",
			damageMirrorOn ? "on" : "off", damageReporter.Size(), damageSent, damageReceived, damageMirror.Size(), damageMirror.Lowered(), damageMirror.Mended(), damageMirror.Failed(),
			damageMirror.Capped(), damageMirror.Deferred(), copiesBack, copiesLost.size(), damageMirror.Dropped(), repairsOn ? "on" : "off", repairsAsked, repairsNotAsked.load(), repairsServed, repairsUnpaid, repairsRefunded);
	}

	std::string DescribeDamageOf(RE::TESObjectREFR* a_ref)
	{
		if (!a_ref) {
			return "error: no such reference";
		}
		const auto id = a_ref->GetFormID();
		bool       destructible = false;
		const auto state = DamageOf(a_ref, &destructible);
		if (!state) {
			return std::format("piece={:08X} kind=actor", id);
		}
		auto out = std::format("piece={:08X} health={} destroyed={} destructible={} loaded={}", id, HealthText(*state), state->destroyed ? 1 : 0, destructible ? 1 : 0,
			a_ref->Get3D() ? 1 : 0);
		if (const auto actor = a_ref->As<RE::Actor>()) {
			out += std::format(" turret=1 lifeState={} hp={:.1f}", static_cast<std::int32_t>(static_cast<RE::ActorState&>(*actor).lifeState), TurretHealth(*actor));
		}
		if (const auto key = KeyOfCopy(id); key && IsCopy(a_ref)) {
			const auto wanted = damageMirror.Wanted(*key);
			out += std::format(" kind=copy builder={} theirs={:08X} wanted={} wantedHealth={} wantedDestroyed={}", key->first, key->second, wanted ? 1 : 0,
				wanted ? HealthText(*wanted) : std::string{ "none" }, wanted && wanted->destroyed ? 1 : 0);
		} else {
			const auto said = damageReporter.Said(id);
			out += std::format(" kind={} tracked={} said={} saidHealth={} saidDestroyed={}", OwnPiece(*a_ref, true) ? "own" : "other", damageReporter.Tracks(id) ? 1 : 0, said ? 1 : 0,
				said ? HealthText(*said) : std::string{ "none" }, said && said->destroyed ? 1 : 0);
		}
		return out;
	}

	void ApplyResources(const Protocol::ResourceStates& a_resources)
	{
		for (const auto& entry : a_resources.entries) {
			theirResources.Set(a_resources.playerId, entry);
		}
		resourcesReceived += static_cast<std::uint32_t>(a_resources.entries.size());
	}

	bool SetPowerWantForDev(std::uint32_t a_player, std::uint32_t a_ref, bool a_powered)
	{
		return mirror.Set(a_player, WorkshopPower::Entry{ a_ref, a_powered });
	}

	void OnPlayerJoined()
	{
		reporter.SendAll();
		damageReporter.SendAll();
		rackReporter.SendAll();
		resources.SendAll();
		usedReporter.SendAll();
		animReporter.SendAll();
	}

	void OnPlayerLeft(std::uint32_t a_playerId)
	{
		mirror.Freeze(a_playerId);
		animMirror.ForgetBuilder(a_playerId);  // back again, their game sends them all
		editorTrail.Forget(a_playerId);
		damageMirror.ForgetPlayer(a_playerId);  // their copies stay as wrecked as they were last told
		racksHeard.ForgetPlayer(a_playerId);    // their racks' copies are bare: nobody can say what they wear
		// Their pieces count here no more: off our workbenches now, not at the next look.
		theirResources.Forget(a_playerId);
		PutResourcesOn(Clock::now());
	}

	void BeforeSave()
	{
		if (!Available()) {
			return;
		}
		// Our own settlers put away at the host's settlements (PutAway::Settlers) are saved standing: their disabled flag is
		// cleared for the save, the flag a save writes, and set again as it is written (AfterSaveSettlers), as SaveGuard does
		// with the temporary flag. Only the flag: nothing else of the actor changes, and the save's work may be off the main thread.
		// Every one we hold is in memory here (persistent, in an attached cell: SettlersGuardFrame), and only those whose disable
		// is ours are cleared: the game's own disable is saved as it is.
		{
			std::scoped_lock l{ settlersAwayLock };
			SettlerFlags     flags;
			const auto       saved = settlersAway.BeforeSave(flags);
			settlersSaved += saved;
			if (saved != 0) {
				REX::INFO("WorkshopSync: {} of our own settlers put away at the host's settlements are saved standing", saved);
			}
		}
		// The copies this save may hold, named in its co-save record (first: whatever happens after, the record is this save's):
		// a load of it removes them out of a session. One removed below before the save is written is found gone at the load.
		{
			std::vector<SavedCopies::Entry> held = savedCopies.Unsettled();
			for (const auto& [key, copy] : copies) {
				held.push_back({ copy.id, copy.base });
			}
			for (const auto& copy : graveyard) {
				held.push_back({ copy.id, copy.base });
			}
			auto record = SavedCopies::Encode(held);
			std::scoped_lock l{ savedCopiesLock };
			savedCopiesRecord = std::move(record);
		}
		SharedBeforeSave();  // nothing half-made of the shared workshop goes into the save (then the audits net the rest)
		AuditPower("save");
		// A copy shown powered is saved running (its graph keeps the state), and a load brings it back running with no
		// session to stop it: shown unpowered for the save, powered again after (AfterSave). A light's light is let be (no
		// save keeps it: ShowPoweredHow).
		MirrorEngine engine;
		engine.forSave = true;
		hushTook.fill(0);
		const auto start = Clock::now();
		mirror.Hush(engine, start);
		hushUsLast = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
		hushUsMax = (std::max)(hushUsMax, hushUsLast);
		// What it touched and what it let be, whenever there is a copy to look at: a save in a big settlement says how many
		// of its copies the save went through, and a crash just after has the count in the log before it.
		const auto& t = mirror.LastHush();
		if (t.kept > 0) {
			const auto took = [](Took a_took) { return hushTook[static_cast<std::size_t>(a_took)]; };
			REX::INFO("WorkshopSync: {} friends' pieces shown unpowered for the save (graph took {}, graph dark already {}, belt stopped {}, light or nothing to show {}) of {} "
					  "kept, {} powered, {} unpowered but running stopped; let be: {} still hushed, {} not shown yet, {} not drawn here, {} the game refused; {:.2f} ms",
				t.hushed, took(Took::kGraph), took(Took::kDark), took(Took::kBelt), took(Took::kLight) + took(Took::kNothing) + took(Took::kLit), t.kept, t.powered,
				t.stopped, t.stillHushed, t.notShown, t.notDrawn, t.refused, static_cast<double>(hushUsLast) / 1000.0);
		}
	}

	std::string SetHushLogForDev(bool a_each)
	{
		hushLogEach = a_each;
		return std::format("hushlog={}", a_each ? "on" : "off");
	}

	void BeforeSaveResources()
	{
		// What friends' pieces count for on our workbenches is the session's alone: off for the save, on again after
		// (AfterSave). What couldn't come off (no such workbench here now), or anything still on should the hush throw, goes
		// in this save's record, for a load to take off; never an earlier save's.
		{
			std::scoped_lock l{ resourceRecordLock };
			resourceRecord.BeforeSave();
		}
		const auto said = [] {
			std::scoped_lock l{ resourceRecordLock };
			resourceRecord.Hushed(onBenches.On());
		};
		BenchEngine benches;
		std::size_t off = 0;
		try {
			SeeMainMenu();  // a coc world's first save: the world before's values aren't taken off it as if they were on
			off = onBenches.Hush(benches, Clock::now());
		} catch (...) {
			said();
			throw;
		}
		said();
		resourcesHushed += static_cast<std::uint32_t>(off);
		if (off > 0) {
			REX::INFO("WorkshopSync: {} values of friends' pieces taken off our workbenches for the save", off);
		}
		if (!onBenches.On().empty()) {
			REX::WARN("WorkshopSync: {} workbenches kept friends' pieces' worth through the hush; the save's record names them", onBenches.On().size());
		}
	}

	void AfterSaveSettlers()
	{
		std::scoped_lock l{ settlersAwayLock };
		SettlerFlags     flags;
		settlersAway.AfterSave(flags);
	}

	void AfterSave()
	{
		mirror.SaveDone();
		racksDressed.SaveDone();
		onBenches.SaveDone();
		PutResourcesOn(Clock::now());
	}

	std::vector<std::uint8_t> ResourceSaveRecord()
	{
		std::scoped_lock l{ resourceRecordLock };
		return resourceRecord.Take();
	}

	void LoadResourceRecord(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve)
	{
		auto held = ResourceMirror::DecodeRecord(a_bytes);
		std::erase_if(held, [&](auto& a_bench) {
			a_bench.first = a_resolve(a_bench.first).value_or(0);
			return a_bench.first == 0;
		});
		std::scoped_lock l{ resourceRecordLock };
		resourcesLoaded = std::move(held);
	}

	void RevertResourceRecord()
	{
		std::scoped_lock l{ resourceRecordLock };
		resourcesLoaded.clear();
	}

	std::vector<std::uint8_t> CopiesSaveRecord()
	{
		std::scoped_lock l{ savedCopiesLock };
		return std::exchange(savedCopiesRecord, {});
	}

	void LoadCopiesRecord(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve)
	{
		auto entries = SavedCopies::Decode(a_bytes);
		if (!entries) {
			REX::WARN("WorkshopSync: the save's record of copies ({} bytes) could not be read: its copies are left as they are", a_bytes.size());
			return;
		}
		// A copy's id was made at run time: the save's own, the same after its load whatever the load order (no plugin's index to
		// map). Its base is a plugin's form: mapped for the load order, and an entry whose plugin is gone is dropped.
		std::erase_if(*entries, [&](SavedCopies::Entry& a_entry) {
			a_entry.base = a_resolve(a_entry.base).value_or(0);
			return a_entry.base == 0;
		});
		std::scoped_lock l{ savedCopiesLock };
		savedCopiesRead = std::move(*entries);
	}

	void RevertCopiesRecord()
	{
		std::scoped_lock l{ savedCopiesLock };
		savedCopiesRead.clear();
	}

	bool IsCopyMarked(const RE::TESObjectREFR& a_ref)
	{
		if (!Available()) {
			return false;
		}
		return Blocked(a_ref);
	}

	bool PlayersOwnPiece(RE::TESObjectREFR& a_ref)
	{
		return !a_ref.IsDeleted() && IsWorkshopObject(&a_ref) && !IsCopy(&a_ref) && !InGraveyard(&a_ref) && !Blocked(a_ref);
	}

	namespace
	{
		BuiltWalk::ActorFacts PieceFactsOf(RE::Actor& a_actor)
		{
			BuiltWalk::ActorFacts facts;
			facts.ref = a_actor.GetFormID();
			facts.copy = IsCopy(&a_actor) || InGraveyard(&a_actor) || Blocked(a_actor);
			const auto bench = facts.copy ? nullptr : BenchOf(a_actor);
			facts.linked = bench && IsWorkbenchAnchor(bench);
			if (facts.linked) {
				const auto baseId = BaseIdOf(a_actor);
				const auto base = baseId != 0 ? RE::TESForm::GetFormByID<RE::TESBoundObject>(baseId) : nullptr;
				facts.builds = base && Buildable(base);
				facts.shares = SettlementRunners::SharesOlder(RunnerOf(bench->GetFormID()), ourId, BuiltWalk::Shares(hosting, HostRules::Get()));
				std::scoped_lock l{ actorPiecesLock };
				facts.reported = actorPieces.contains(facts.ref);
			}
			return facts;
		}
	}

	BuiltWalk::ActorPiece PieceActor(RE::Actor& a_actor)
	{
		MainThread::Assert("WorkshopSync::PieceActor");
		return BuiltWalk::PieceActor(PieceFactsOf(a_actor));
	}

	bool IsFriendsRack(RE::Actor& a_actor) { return IsRackCopy(a_actor); }

	bool EndsSpawn(RE::Actor& a_actor)
	{
		MainThread::Assert("WorkshopSync::EndsSpawn");
		return BuiltWalk::EndsSpawn(PieceFactsOf(a_actor), a_actor.IsDead(false));
	}

	bool HoldsAnything(RE::TESObjectREFR* a_ref)
	{
		return a_ref && HoldsItems(a_ref);
	}

	void SetBlockCopies(bool a_block)
	{
		blockCopies = a_block;
		if (!Available()) {
			return;
		}
		static Runtime::Relocation<RE::BGSKeyword**> keyword{ BLOCK_INTERACTION_KEYWORD };
		if (!*keyword) {
			return;
		}
		std::vector<std::uint32_t> ids;
		{
			std::scoped_lock l{ copyIdsLock };
			ids = copyIds.Ids();
		}
		for (const auto id : ids) {
			if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(id); ref && IsCopy(ref)) {
				if (a_block) {
					BlockInteraction(*ref);
				} else if (Blocked(*ref)) {
					ref->RemoveKeyword(*keyword);
				}
			}
		}
	}

	std::string AuditNow()
	{
		const auto before = untied;
		AuditPower("dev");
		return std::format("audit: found={} detached={} retired={}", untied.found - before.found, untied.detached - before.detached, untied.retired - before.retired);
	}

	bool ShowPoweredForDev(RE::TESObjectREFR* a_ref, bool a_on)
	{
		return a_ref && ShowPowered(*a_ref, a_on);
	}

	std::string DescribeCopies()
	{
		std::size_t loaded = 0;
		std::string list;
		for (const auto& [key, copy] : copies) {
			const auto ref = Live(copy);
			loaded += ref != nullptr;
			list += std::format("; {:08X}{}={}:{:08X}", copy.id, ref ? "" : " (not loaded)", key.first, key.second);
		}
		const auto unloaded = std::ranges::count_if(graveyard, [](const Copy& a_copy) { return !a_copy.ref.get(); });
		return std::format("{} copies ({} loaded), found again={}, graveyard={} ({} not loaded), lightsMade={}", copies.size(), loaded, refound, graveyard.size(), unloaded,
			       copyLightsMade.load()) +
		       list;
	}

	std::optional<std::pair<std::uint32_t, std::uint32_t>> BuiltContainerKey(RE::TESObjectREFR& a_ref)
	{
		MainThread::Assert("WorkshopSync::BuiltContainerKey");
		const auto id = a_ref.GetFormID();
		const auto base = a_ref.GetObjectReference();
		if (!Protocol::IsBuiltHolderRef(id) || a_ref.IsDeleted() || !base || !base->Is(RE::ENUM_FORM_ID::kCONT) || IsWorkbenchAnchor(&a_ref)) {
			return std::nullopt;
		}
		for (const auto& [key, copy] : copies) {
			if (copy.id == id) {
				const auto live = Live(copy);
				return live.get() == &a_ref ? std::optional{ key } : std::nullopt;
			}
		}
		if (PlayersOwnPiece(a_ref)) {
			return std::pair<std::uint32_t, std::uint32_t>{ 0, id };
		}
		return std::nullopt;
	}

	std::uint32_t LiveCopyOf(std::uint32_t a_builder, std::uint32_t a_ref)
	{
		MainThread::Assert("WorkshopSync::LiveCopyOf");
		const auto it = copies.find({ a_builder, a_ref });
		if (it == copies.end()) {
			return 0;
		}
		const auto live = Live(it->second);
		const auto base = live ? live->GetObjectReference() : nullptr;
		if (!live || live->IsDeleted() || !live->GetParentCell() || !base || !base->Is(RE::ENUM_FORM_ID::kCONT)) {
			return 0;
		}
		return live->GetFormID();
	}

	std::string DescribePutAway()
	{
		MainThread::Assert("WorkshopSync::DescribePutAway");
		return DescribePutAwayState() + "; " + WorkshopCleared::Describe();
	}

	std::string DescribeRack(RE::TESObjectREFR* a_ref)
	{
		MainThread::Assert("WorkshopSync::DescribeRack");
		const auto rack = a_ref ? a_ref->As<RE::Actor>() : nullptr;
		return rack ? DescribeOwnRack(*rack) : "error: usage: wsracks <refHex>, an armor rack";
	}

	std::string DescribeClearable(RE::TESObjectREFR* a_bench, float a_radius)
	{
		MainThread::Assert("WorkshopSync::DescribeClearable");
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto tes = RE::TES::GetSingleton();
		if (!a_bench || !IsWorkbenchAnchor(a_bench) || !player || !tes) {
			return "error: no such workbench, or not in game";
		}
		std::vector<RE::NiPointer<RE::TESObjectREFR>> around;
		tes->ForEachReferenceInRange(player->data.location, a_radius, [&](RE::TESObjectREFR* a_ref) {
			if (a_ref && Protocol::IsShareableRef(a_ref->GetFormID()) && !a_ref->IsDisabled() && !a_ref->IsDeleted()) {
				around.emplace_back(a_ref);
			}
			return RE::BSContainer::ForEachResult::kContinue;
		});
		std::map<std::string_view, std::size_t> counts;
		std::string                             ids;
		std::size_t                             listed = 0;
		for (const auto& ref : around) {
			const std::string_view what = WorkshopCleared::WhatOf(ClearedWorkshop(), *a_bench, *ref);
			++counts[what];
			if (what == "hidden" && listed < 40) {
				++listed;
				ids += std::format(" {:08X}", ref->GetFormID());
			}
		}
		std::string out = std::format("clearable: {} looked at", around.size());
		for (const auto& [what, count] : counts) {
			out += std::format(" {}={}", what, count);
		}
		return out + " |" + ids;
	}

	std::string PutAwayByHand(RE::TESObjectREFR* a_ref, std::string_view a_mode)
	{
		MainThread::Assert("WorkshopSync::PutAwayByHand");
		if (!a_ref) {
			return "error: no such reference";
		}
		if (a_mode == "cull" || a_mode == "both") {
			PutAwayHide(*a_ref, true, a_mode == "both");
		} else if (a_mode == "collision") {
			PutAwayHide(*a_ref, false, true);
		} else if (a_mode == "off") {
			const auto root = a_ref->Get3D();
			PutAwayShow(*a_ref, reinterpret_cast<std::uintptr_t>(root), true);
		} else if (a_mode != "status") {
			return "error: usage: wsputaway [<refHex> [cull|collision|both|off]]";
		}
		const auto root = a_ref->Get3D();
		const bool away = putAway.Has(a_ref->GetFormID()) || WorkshopCleared::Hides(a_ref->GetFormID());
		return std::format("{:08X}: 3D={} culled={} away={} at ({:.1f}, {:.1f}, {:.1f}) mode={}", a_ref->GetFormID(), root != nullptr, root && root->GetAppCulled(), away, a_ref->data.location.x, a_ref->data.location.y,
			a_ref->data.location.z, a_mode);
	}

	std::string DescribePower()
	{
		return std::format("power: placed={} placedTold={} block={} blocked={} audits={} found={} detached={} retired={} wiresRemoved={} benches={} tracked={} sent={} received={} mirrored={} shown={} showCalls={} givenUp={} redrawsCapped={} hushed={} lightLapses={} beltsSwitched={} graphRefused={} graphAlready={} graphWaits={} mirrorDropped={} keptTied={} auditSkips={} strays={} strayHushed={} strayGivenUp={} hushLast={}/{} hushMsLast={:.2f} hushMsMax={:.2f} hushLog={} pollMsMax={:.2f} buried={} buriedNoRecord={} recordsKept={} buriedPersistent={} basesDropped={} buriedWatched={} reburied={} reburyGivenUp={} savedCopies={} savedLoaded={} savedRemoved={} savedKept={} savedNotOurs={} savedGone={}",
			placedPieces.Size(), placedPieces.Told(), blockCopies, copiesBlocked, audits, untied.found, untied.detached, untied.retired, wiresUntied, powerBenches.size(), reporter.Size(), powerSent, powerReceived, mirror.Size(),
			mirror.Shown(), powerShown, mirror.GivenUp(), mirror.RedrawsCapped(), mirror.Hushed(), mirror.Lapses(), beltsSwitched, graphRefused, graphAlready, graphWaits, mirror.Dropped(), keptTied.Size(), auditSkips,
			strays.Size(), strays.Hushed(), strays.GivenUp(), mirror.LastHush().hushed, mirror.LastHush().powered, static_cast<double>(hushUsLast) / 1000.0,
			static_cast<double>(hushUsMax) / 1000.0, hushLogEach ? "on" : "off", static_cast<double>(pollUsMax) / 1000.0, recordsDropped, recordsNone, recordsKept, recordsPersistent, basesDropped, buriedBook.Size(), reburied, reburyGivenUp,
			savedCopies.Size(), savedCopies.Loaded(), savedCopies.Removed(), savedCopies.KeptBySession(), savedCopies.NotOurs(), savedCopies.AlreadyGone());
	}

	std::string DescribeResources()
	{
		std::string out = std::format("resources: tracked={} counting={} owed={} sent={} received={} kept={} dropped={} benches={} changes={} hushed={} hushing={} loading={} mainMenu={} leftover={} pollMsMax={:.2f}",
			resources.Size(), resources.Counting(), resources.Owed(), resourcesSent, resourcesReceived, theirResources.Size(), theirResources.Dropped(), onBenches.On().size(), resourceChanges,
			resourcesHushed, onBenches.Hushed(), onBenches.Loading(), onBenches.AtMainMenu(), resourcesLeftover, static_cast<double>(resourcePollUsMax) / 1000.0);
		for (const auto& [bench, values] : onBenches.On()) {
			out += std::format("; {:08X}", bench);
			for (std::size_t k = 0; k < ResourceMirror::KINDS; ++k) {
				if (values[k] != 0.0f) {
					out += std::format(" {}={:.2f}", ResourceMirror::NAMES[k], values[k]);
				}
			}
		}
		return out;
	}

	std::string DescribeGrids(RE::TESObjectREFR* a_bench)
	{
		std::vector<RE::TESObjectREFR*> benches;
		if (a_bench) {
			benches.push_back(a_bench);
		} else {
			benches = PowerBenches();
		}
		PowerEngine engine;
		std::string out = std::format("{} workbenches", benches.size());
		std::size_t copiesNamed = 0, gone = 0;
		for (const auto bench : benches) {
			const auto grids = GridsOf(bench);
			if (grids.empty() && !a_bench) {
				continue;
			}
			out += std::format("; {:08X}: {} grids", bench->GetFormID(), grids.size());
			for (const auto& grid : grids) {
				const auto named = WorkshopPower::Named(grid);
				out += std::format(" [nodes={} links={} powered={}", grid.nodes.size(), grid.edges.size(), grid.powered.size());
				if (a_bench) {  // one workbench asked for: its grids' pieces too (the rig looks for its pieces among them: 2026-11-11, a grid of 22 links
					// listed its first 8 only, and the pieces the rig looked for were past them)
					constexpr std::size_t GRID_LISTED = 64;
					for (std::size_t i = 0; i < grid.nodes.size() && i < GRID_LISTED; ++i) {
						out += std::format(" n{:08X}", grid.nodes[i]);
					}
					for (std::size_t i = 0; i < grid.edges.size() && i < GRID_LISTED; ++i) {
						out += std::format(" e{:08X}>{:08X}/{:08X}", grid.edges[i].node, grid.edges[i].connection, grid.edges[i].connector);
					}
				}
				for (const auto id : named) {
					const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(id);
					if (engine.IsCopy(id) || (ref && Blocked(*ref))) {
						out += std::format(" COPY {:08X}", id);
						++copiesNamed;
					} else if (!ref || ref->IsDeleted()) {
						out += std::format(" GONE {:08X}", id);
						++gone;
					}
				}
				out += "]";
			}
		}
		return out + std::format("; copies named={} gone named={}", copiesNamed, gone);
	}

	std::uint32_t CopiesMade()
	{
		return scriptsAtCreate + scriptsAtFinish + copiesWithoutScripts;
	}

	std::string Describe()
	{
		std::uint32_t droppedNow = 0;
		std::size_t   unsent = 0;
		{
			std::scoped_lock l{ outLock };
			droppedNow = dropped;
			unsent = outgoing.Size();
		}
		return std::format("workshop: reported={} unsent={} dropped={} copies={} placed={} moved={} recreated={} baseMismatch={} scrapped={} rescued={} handedOn={} worldScrapped={} adopted={} oursThere={} leftovers={} twinned={} untwinned={} twins={} refused={} emptied={} pending={} inbox={} applyMsMax={:.1f}", reported, unsent, droppedNow, copies.size(),
			       counts.placed, counts.moved, counts.recreated, counts.baseMismatch, counts.scrapped, itemsRescued, itemsHandedOn, worldScrapped, counts.adopted, counts.oursThere, counts.leftovers, counts.twinned,
			       counts.untwinned, twins.size(), counts.refused, counts.emptied, inbox.Pending().Size(), inbox.Queued(), static_cast<double>(applyUsMax) / 1000.0) +
		       std::format(" savedScraps={} (walked={} disabled={} deleted={} benches={} waiting={} queued={})", walk.Reported(), walk.SeenCounts().refs, walk.SeenCounts().disabled,
				   walk.SeenCounts().deleted, walk.Benches().size(), walk.Waiting(), walk.ToSend()) +
		       std::format(" hostsPiecesTaken={} worldAsked={} anchorRefused={} scrapRefused={} scrapDeferred={} unplaceable={} scripts(atCreate={} atFinish={} copiesWithout={}) copiesWaiting={}", hostsPiecesTaken, worldAsked.load(), anchorRefused, scrapRefused, scrapsDeferred.size(), unplaceable, scriptsAtCreate, scriptsAtFinish, copiesWithoutScripts, graveyard.size()) +
		       std::format(" builtBefore={} (queued={}) wiresDrawn={} movedOwn={} movedOwnAcross={} ownRefused={} ownLinked={} olderForgotten={} settledAgain={} putBack={}", builtWalk.Reported(), builtWalk.Queued(), wiresDrawn, counts.movedOwn, counts.movedOwnAcross, counts.ownRefused, counts.ownLinked, counts.olderForgotten, settledAgain, putBack) +
		       std::format(" scriptBuilt(found={} gone={} moved={} known={} rounds={} unread={} braked={})", compare.Found(), compare.Gone(), compare.MovedPieces(), compare.KnownPieces(),
				   compare.Rounds(), compare.Unread(), compare.BrakedBenches()) +
		       std::format(" armorRacks(copies={} held={} pressesKept={} own={} sent={} heard={} refused={} dressed={} dressings={} takenBack={} unsure={} returned={} remade={})", rackHolds.Size(), racksHeld,
				   rackPressesKept.load(), rackReporter.Size(), rackGearSent, racksHeard.Size(), rackGearRefused, racksDressed.Size(), rackGearDressed, rackGearBack, rackGearUnsure,
				   rackGearReturned, racksRemade) +
		       std::format(" framesCleared={} craftingAtCopies={} craftingUnbenched={}", counts.framesCleared, craftingAtCopies.load(), craftingUnbenched.load()) +
		       std::format(" copyCleanup({})", CopyCleanup::Status()) + [] {
			       std::scoped_lock a{ auditLock };
			       TakeReported();  // what it says it looks for leaves out what we have reported
			       std::uint32_t unheard = 0;
			       {
				       std::scoped_lock r{ reportedLock };
				       unheard = reportedUnheard;
			       }
			       return std::format(" ownLooking={} ownFound={} ownGone={} ownLostLooking={} ownBack={} auditCells={} reportsUnheard={}", audit.Waiting(), audit.Found(), audit.Lost(), audit.LostWaiting(), audit.Restored(), cellAges.Size(), unheard);
		       }();
	}

	std::string DescribeRef(RE::TESObjectREFR* a_ref)
	{
		const auto base = a_ref->GetObjectReference();
		const auto cell = a_ref->GetParentCell();
		const auto& at = a_ref->data.location;
		std::string out = std::format("{:08X} base={:08X} type={} copy={} bench={} disabled={} deleted={} persistent={} record={} cell={:08X} at {:.0f} {:.0f} {:.0f}", a_ref->GetFormID(),
			base ? base->GetFormID() : 0, base ? base->GetFormTypeString() : "none", IsCopy(a_ref), IsBench(a_ref), a_ref->IsDisabled(), a_ref->IsDeleted(),
			(a_ref->GetFormFlags() & PERSISTENT_FLAG) != 0, SaveGuard::HasRecord(a_ref->GetFormID()), cell ? cell->GetFormID() : 0, at.x, at.y, at.z);
		if (const auto list = a_ref->inventoryList) {
			RE::BSAutoReadLock l{ list->rwLock };
			out += std::format(" items={}", list->data.size());
		}
		out += std::format(" blocked={} powerPiece={}", Blocked(*a_ref), IsPowerPiece(*a_ref));
		if (const auto belt = BeltRuns(*a_ref)) {
			out += std::format(" belt={}", *belt ? "running" : "stopped");  // a conveyor belt (ShowPoweredHow)
		}
		// Its owner: a workshop object's assigned settler is its actor owner (how a settler's job shows).
		if (const auto owner = a_ref->GetOwner()) {
			out += std::format(" owner={:08X}", owner->GetFormID());
		}
		for (const auto& [key, copy] : copies) {
			if (copy.id == a_ref->GetFormID() && Live(copy).get() == a_ref) {
				const auto wanted = mirror.Wanted(key);
				out += std::format(" builder={} theirRef={:08X} theirPower={}", key.first, key.second, wanted ? (*wanted ? "on" : "off") : "unknown");
				// What shows its power here: its graph (loaded, still loading, or none named, and what we last told it) and,
				// for a light, whether its light is made (the game gives a lit light an ExtraLight) and whether we show it
				// powered (LightPoweredHook lets its light be made).
				const auto model = a_ref->Get3D();
				const bool namesGraph = model && NamesGraph(*model);
				const auto graph = LoadedGraph(*a_ref);
				static constexpr std::array<const char*, 3> told{ "nothing", "Powered", "Unpowered" };
				out += std::format(" graph={} told={}", graph != 0 ? "loaded" : namesGraph ? "loading" : "none",
					told[static_cast<std::size_t>(graphsTold.Of(copy.id, graph))]);
				if (IsLightBase(*a_ref)) {
					bool shownLit = false;
					{
						std::scoped_lock l{ litLock };
						shownLit = litCopies.contains(copy.id);
					}
					out += std::format(" lit={} shownLit={}", a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kLight) ? "yes" : "no", shownLit ? "yes" : "no");
				}
				break;
			}
		}
		if (IsLightBase(*a_ref) && !IsCopy(a_ref)) {
			out += std::format(" lit={}", a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kLight) ? "yes" : "no");  // a lamp the plugins placed, or our own
		}
		if (BenchOf(*a_ref)) {
			ReporterEngine engine;
			const auto     powered = engine.Powered(a_ref->GetFormID());
			out += std::format(" powered={}", powered ? (*powered ? "yes" : "no") : "n/a");
		}
		const auto extra = a_ref->extraList.get();
		if (!extra) {
			return out;
		}
		if (const auto linked = extra->GetByType<RE::ExtraLinkedRef>()) {
			// ExtraLinkedRef::transientRefs: the list's transient flag, shown so a rig line says whether an entry (the bench's
			// WorkshopItemKeyword one, say) ever sits in a transient list.
			out += std::format(" links(transient={})[", linked->transientRefs ? 1 : 0);
			bool first = true;
			for (const auto& link : linked->linkedRefs) {
				// The target's ID as the entry names it (LinkedTargets::TargetId), never read through the field: an entry the
				// engine keys by ID holds its target's form ID there, and reading that as a pointer crashed a wsinfo scan.
				out += std::format("{}{:08X}={:08X}", first ? "" : " ", link.keyword ? link.keyword->GetFormID() : 0, LinkedTargets::TargetId(link));
				first = false;
			}
			out += "]";
		}
		if (const auto children = extra->GetByType<RE::ExtraLinkedRefChildren>()) {
			std::size_t shown = 0;
			for (const auto& child : children->linkedChildren) {
				const auto ref = child.REFR.get();
				if (shown++ < 24) {
					out += std::format(" child[{:08X}]={:08X}", child.keyword ? child.keyword->GetFormID() : 0, ref ? ref->GetFormID() : 0);
				}
			}
			out += std::format(" children={}", children->linkedChildren.size());
		}
		if (const auto power = extra->GetByType<RE::ExtraPowerLinks>()) {
			for (const auto& link : power->powerLinks) {
				out += std::format(" power={:08X}/{}", link.formID, link.linkType);
			}
		}
		if (const auto spline = extra->GetByType<RE::ExtraBendableSplineParams>()) {
			const auto raw = reinterpret_cast<const float*>(reinterpret_cast<const std::uint8_t*>(spline) + 0x18);
			out += std::format(" spline slack={:.2f} thickness={:.2f} half={:.1f},{:.1f},{:.1f} detached={}", raw[0], raw[1], raw[2], raw[3], raw[4],
				*(reinterpret_cast<const std::uint8_t*>(spline) + 0x2C));
		}
		for (std::int32_t type = 0; type < RE::EXTRA_DATA_TYPE::kTotal; ++type) {
			if (extra->HasType(static_cast<RE::EXTRA_DATA_TYPE>(type))) {
				out += std::format(" x{:02X}", type);
			}
		}
		return out;
	}

	std::string DescribeBenches(RE::TESObjectREFR* a_ref)
	{
		if (a_ref && !IsBench(a_ref)) {
			// What the walk makes of this reference.
			if (const auto why = WhyNotScrapped(a_ref)) {
				return std::format("{:08X}: not reported: {}", a_ref->GetFormID(), why);
			}
			WalkEngine engine;
			const auto bench = walk.BenchFor(engine, a_ref->GetFormID(), SpaceOf(a_ref->GetParentCell()));
			return bench ? std::format("{:08X}: scrapped junk in the build area of workbench {:08X}", a_ref->GetFormID(), bench) :
			               std::format("{:08X}: scrapped junk, but in no build area of a workbench seen", a_ref->GetFormID());
		}
		std::vector<RE::TESObjectREFR*> refs;
		if (a_ref) {
			refs.push_back(a_ref);
		} else {
			for (const auto& bench : walk.Benches()) {
				if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(bench.id)) {
					refs.push_back(ref);
				}
			}
		}
		const auto  player = RE::PlayerCharacter::GetSingleton();
		std::string out = std::format("{} workbenches", refs.size());
		for (const auto ref : refs) {
			const auto& at = ref->data.location;
			const bool  inside = player && SpaceOf(player->GetParentCell()) == SpaceOf(ref->GetParentCell()) && InBuildArea(*ref, player->data.location);
			out += std::format("; {:08X} at {:.0f} {:.0f} {:.0f}, {:.0f} away{}", ref->GetFormID(), at.x, at.y, at.z, player ? at.GetDistance(player->data.location) : 0.0f,
				inside ? ", you are in its build area" : "");
		}
		return out;
	}
}
