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
#include "game/WorkshopShared.h"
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
#include "game/StoryAliases.h"
#include "game/HookChain.h"
#include "MainThread.h"
#include "Text.h"
#include "trace/Mark.h"

#include <set>

namespace WorkshopSync
{
	namespace Parts
	{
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

		// What Bury buried this session (not persistent, so with its record dropped), watched in case its cell's next load makes
		// it again all the same (BuriedPieces; LookAtBuried). A load forgets it: the ids name the loaded game's references then.
		BuriedPieces::Book            buriedBook;
		std::uint32_t                 buriedSaid = 0;      // burials said in the log this session (the first BURIED_SAID)
		constexpr std::uint32_t       BURIED_SAID = 64;    // a leave buries a settlement's worth of copies at once
		std::uint32_t                 reburied = 0;        // buried ones found back alive and buried again
		std::uint32_t                 reburyGivenUp = 0;   // ...back again past BuriedPieces::MAX_BURIALS: left to SaveGuard
		Clock::time_point             nextBuriedLook{};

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

		void NoteIfGone(const Copy& a_copy, RE::TESObjectREFR& a_ref);
		void RenewCopyId(const Copy& a_copy);
		void CountBeforeEngineRemoves(RE::TESObjectREFR& a_ref);  // a wire of ours not counted yet, at its destroyed event (below)
		void UnlinkFromBench(RE::TESObjectREFR& a_ref);           // off its workbench as the engine unlinks a piece (below)
		// ...and the engine's placed event for that copy, which its drop sends: undone when the copy is let go.
		void SharedBeforeSave();
		// The last reference a destroyed event named, on the main thread: what the host's store for a friend reads after its one
		// engine call (the engine's store deletes a created piece deferred, so the reference may be neither disabled nor deleted yet).
		std::uint32_t destroyedHere = 0;

		// The copy's reference: through its handle, or, once that names nothing (its cell unloaded), the reference under its
		// ID while that is the copy (WorkshopApply::SameCopy) and no workshop object of ours (an ID something else freed
		// and our own build took since), whose handle is kept from then on. None while its cell isn't loaded. Its graph is
		// made anew with its 3D: what we told the old one is forgotten. The look under its ID is put off for LOOK_AGAIN_AFTER
		// after a miss, unless a_now: one whose answer decides whether the copy is gone (WorkshopApply::Place's Refind).
		RE::NiPointer<RE::TESObjectREFR> Live(const Copy& a_copy, bool a_now)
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
		WorkshopGraveyard::List<Copy, CopyId>               graveyard;  // copies waiting to be deleted (WorkshopGraveyard.h)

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
			shape.thickness = SharedWorkshop::WireThickness(raw[1]);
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

		WireAgain::Unshaped               unshapedWires;       // our wires with no shape to tell, looked at again (LookAtUnshaped)
		std::uint32_t                     unshapedTold = 0;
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
					if (!hosting && a_workshop) {  // the host's game finds it again itself (BenchCompare)
						unshapedWires.Refused(a_ref->GetFormID(), a_ref->GetHandle().get_handle(), a_workshop->GetFormID(), Clock::now());
					}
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
			unshapedWires.Told(item.refId);
			NoteActorPiece(*a_ref, a_workshop ? a_workshop->GetFormID() : 0, a_op);
			return true;
		}

		struct UnshapedEngine
		{
			bool Stands(std::uint32_t a_wire, std::uint32_t a_handle, std::uint32_t a_bench)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_wire) };
				if (!ref || ref->GetHandle().get_handle() != a_handle || ref->IsDeleted() || ref->IsDisabled() || IsCopy(ref.get()) || !IsWire(ref->GetObjectReference())) {
					return false;
				}
				const auto bench = BenchOf(*ref);
				return bench && bench->GetFormID() == a_bench && !RunByAnother(a_bench);
			}

			bool Shaped(std::uint32_t a_wire)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_wire) };
				return ref && WireShapeOf(*ref).has_value();
			}

			bool Report(std::uint32_t a_wire, std::uint32_t a_bench)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_wire) };
				const auto                             bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
				if (!ref || !bench || !ReportRef(ref.get(), bench, Protocol::WorkshopOp::kPlaced)) {
					return false;
				}
				++unshapedTold;
				REX::INFO("WorkshopSync: our wire {:08X} at workbench {:08X} has its shape now: told to the others", a_wire, a_bench);
				return true;
			}
		};

		// A friend's game's own wires refused for their shape, looked at again (WireAgain::Unshaped).
		void LookAtUnshaped(Clock::time_point a_now)
		{
			UnshapedEngine engine;
			unshapedWires.Look(engine, a_now);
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
			// A container of ours: the engine put what it held into the workbench, and a friend's move still on its way goes there.
			if (a_ref && a_bench && Protocol::IsBuiltHolderRef(id) && a_ref->GetObjectReference() && a_ref->GetObjectReference()->Is(RE::ENUM_FORM_ID::kCONT)) {
				WorldSync::OwnPieceScrapped(id, a_bench->GetFormID());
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
		std::optional<WorkshopApply::Standing> StandingOf(const Copy& a_copy, bool a_now)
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
			float       thickness = SharedWorkshop::WireThickness(a_shape.thickness);  // the session may keep one from before #1521
			float       slack = a_shape.slack;
			RE::NiPoint3 half{ a_shape.halfExtents[0], a_shape.halfExtents[1], a_shape.halfExtents[2] };
			bool        detached = false;
			a_ref.extraList->SetBendableSplineInfo(&thickness, &slack, &half, &detached);
			unbuiltWires.push_back({ a_ref.GetHandle(), Clock::now() });
		}

		// A wire of ours strung for a friend before #1521, in the save with no thickness of its own: given the usual one, and drawn again.
		void MendWire(RE::TESObjectREFR& a_ref)
		{
			const auto params = a_ref.extraList && IsWire(a_ref.GetObjectReference()) ? a_ref.extraList->GetByType<RE::ExtraBendableSplineParams>() : nullptr;
			if (!params) {
				return;
			}
			const float has = reinterpret_cast<const float*>(reinterpret_cast<const std::uint8_t*>(params) + 0x18)[1];
			float       thickness = SharedWorkshop::WireThickness(has);
			if (thickness == has) {
				return;
			}
			float slack = reinterpret_cast<const float*>(reinterpret_cast<const std::uint8_t*>(params) + 0x18)[0];
			a_ref.extraList->SetBendableSplineInfo(&thickness, &slack);
			unbuiltWires.push_back({ a_ref.GetHandle(), Clock::now() });
			REX::INFO("WorkshopSync: our wire {:08X} was {} thick, now {}", a_ref.GetFormID(), has, thickness);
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

		// ---- Copies workshop mode can't pick -----------------------------------------------------------------------------

		// The default object WorkshopBlockInteractionKeyword's keyword (a BGSKeyword*): workshop mode won't pick a
		// reference that has it (Workshop's pick test, 2195179, which the picker 2195312 asks), so it can't be wired,
		// stored, scrapped or moved there.
		constexpr REL::ID BLOCK_INTERACTION_KEYWORD{ 0, 0, 4797360 };

		bool                     blockCopies = true;  // dev (wspower block off): copies can be picked, to try the repair
		std::uint32_t            copiesBlocked = 0;
		std::set<std::uint32_t>  powerBenches;       // workbenches seen in loaded cells, and ones a copy was linked to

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
			StoryAliases::CopyGoes(a_ref->GetFormID());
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
			TakeOffPower(a_ref->GetFormID());
		}

		// Every copy that goes is deleted here (Remove, the graveyard's sweep, a save's copies after a load), so its scripts'
		// cleanup is run here first: a copy whose bound scripts hold the settlement's bookkeeping script gets its
		// HandleDeletion queued, as the game's scrap calls it, and the furniture markers and damage helper its scripts placed
		// in our game go with it (CopyCleanupRules). One the game keeps tied into our power is switched off and kept, not
		// deleted (Retire): its markers go all the same.
		void Delete(RE::TESObjectREFR* a_ref, const char* a_why, std::uint32_t a_heir)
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
			StoryAliases::CopyGoes(a_copy.id);  // before it waits, too: no quest holds one on its way out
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

		MachineShare::AnimMirror animMirror;  // friends' machines' animation events, given to their copies (MachineFrame)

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

	namespace Parts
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

	namespace Parts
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

		// Workshop mode's placement item (an ObjectRefHandle; Workshop::SetSelectedEditItem's): the new piece's ghost while one is
		// placed, the grabbed piece while one is held, and otherwise the piece merely highlighted under the crosshair. Held in
		// the player's hands only with the active-edit byte set (Workshop::HasActiveEditItem: the handle and +30F6EE8 != 0);
		// Workshop::CanPlaceItem is the handle and +30F6EE7 == 1 (the ghost green; while a wire is held, the update copies the
		// spline status there, whose other values say why not). A pending piece of ours held is not adopted until it is put down.
		constexpr REL::ID PLACEMENT_ITEM{ 4797235 };
		constexpr REL::ID ACTIVE_EDIT{ 4797147 };
		// Workshop::ItemNeedsRepair(TESObjectREFR*): what the menu's Accept asks of the highlighted piece after its select test
		// (2224981): yes leads to the engine's repair, no to the grab. A leaf reader. A damaged copy is never let through
		// to either by the grab key (SharedMove::OnGrabKey).
		constexpr REL::ID ITEM_NEEDS_REPAIR{ 2195056 };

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
		WaitingOwn::Book                                 waitingOwn;
		WaitingOwn::Notices                              waitingNotices;
		WaitingOwn::Absence                              waitingAbsent;
		std::map<std::uint32_t, WaitingWord>             waitingWords;  // by our piece's reference
		std::map<std::uint32_t, SharedWorkshop::Pending> waitingEdits;
		std::vector<Protocol::WorkshopRequest>           waitingAgain;  // asked again after a link failure, some at a time
		std::uint32_t                                    waitingCursor = 0;
		std::uint32_t                                    waitingWordCursor = 0;
		Clock::time_point                                nextWaitingLook{};
		std::uint32_t                                    waitsTold = 0;      // requests of ours told to wait
		std::uint32_t                                    waitedAdopted = 0;  // builds that waited and became the host's
		std::uint32_t                                    waitedRemoved = 0;  // ...another friend scrapped
		std::uint32_t                                    waitedGone = 0;     // ...gone here, and reported so
		std::uint32_t                                    wiresWaiting = 0;   // wires to a piece that waits: taken off
		RefSet                   madeHere;  // our pieces adopted as copies, and our wires taken off: no grid of ours may name them
		HiddenCopies::Watch      hiddenCopies;      // copies the workbench's scripts were told were scrapped: a mod may switch them off
		std::uint32_t            hiddenShown = 0;   // ...that one did, switched back on
		SharedMove::Grab                                    grab;
		std::mutex                                          grabLock;
		std::atomic<bool>                                   grabPlaced{ false };
		std::map<std::uint32_t, MoveAsked>                  movesWaiting;
		std::vector<std::pair<Key, Protocol::WorkshopItem>> heldBack;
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
		std::vector<HeldBuild> heldBuilds;
		std::uint32_t          heldReplaced = 0;  // the piece just placed has the ID of one that was kept back (PlacedAnew)
		std::uint32_t          requestsHeld = 0;
		std::uint32_t          buildsTakenBack = 0;
		// What the workshop keys' hooks (the UI's thread) may know of the requests, adoptLater and our grids: set by the main
		// thread (PublishAsked, every frame; MarkAsked as it opens a request), read under askedLock (SharedWorkshop::AskedView).
		std::mutex                askedLock;
		SharedWorkshop::AskedView askedView;
		Clock::time_point         gridNamedPublished{};
		std::vector<WireToCount> wiresToCount;
		std::uint32_t            wiresCounted = 0;
		std::uint32_t            wiresUncounted = 0;  // drawn, but the budget's AddObject added nothing for them by WIRE_COUNT_GIVE_UP
		std::uint32_t            wiresOffUncounted = 0;      // taken off by us before they were counted: nothing taken out of the budget (Unbuild)
		std::uint32_t            wiresCountedAtRemoval = 0;  // ...by the engine's DestroyItem: counted at its destroyed event, before its removal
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

		// What our player's hands are on (SharedMove::HostHands), told each frame by SharedFrame and by the Accept key's hook.
		SharedMove::HostHands hostHands;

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
			const auto named = SharedWorkshop::Strays(AllGrids(), madeHere.Ids(HandleOf));  // never a piece built since that has the ID of one gone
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
		SettlersWelcome();
		if (a_hostId == 0) {
			REX::INFO("WorkshopSync: no host's game in the session (a dedicated server): the shared workshop asks nothing");
		}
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
			source->RegisterSink(PressWatcher());
		}
		RE::Workshop::RegisterForItemPlaced(&placedSink);
		RE::Workshop::RegisterForItemMoved(&movedSink);
		RE::Workshop::RegisterForItemDestroyed(&destroyedSink);
		REX::INFO("WorkshopSync: watching workshop placements");
	}

	namespace Parts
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
		LookAtUnshaped(now);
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
		NumbersFrame(now);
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
		unshapedWires.Clear();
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
		lookMirror.Clear();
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
		unshapedWires.Clear();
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
		lookMirror.Invalidate();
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
		lookMirror.Invalidate();
		damageMirror.Invalidate();
		copiesLost.clear();
		graphsTold.Clear();  // the copies' graphs are made anew, and an address may come back for another
		powerBenches.clear();
		benchWorld = 0;
		ForgetAllCopies();
		resources.Clear();  // the world loaded is no session's (its workbenches hold none of ours: OnGameLoaded forgot them)
	}

	void ApplyDamage(const Protocol::PieceDamages& a_damage)
	{
		for (const auto& entry : a_damage.entries) {
			damageMirror.Set(a_damage.playerId, entry);
		}
		damageReceived += static_cast<std::uint32_t>(a_damage.entries.size());
	}

	void ApplyResources(const Protocol::ResourceStates& a_resources)
	{
		for (const auto& entry : a_resources.entries) {
			theirResources.Set(a_resources.playerId, entry);
		}
		resourcesReceived += static_cast<std::uint32_t>(a_resources.entries.size());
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
		HushPower();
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

	namespace Parts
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

	std::optional<std::pair<std::uint32_t, std::uint32_t>> BuiltContainerKey(RE::TESObjectREFR& a_ref)
	{
		const auto base = a_ref.GetObjectReference();
		return base && base->Is(RE::ENUM_FORM_ID::kCONT) ? BuiltPieceKey(a_ref) : std::nullopt;
	}

	std::uint32_t CopyOfPiece(std::uint32_t a_builder, std::uint32_t a_ref)
	{
		MainThread::Assert("WorkshopSync::CopyOfPiece");
		const auto it = copies.find({ a_builder, a_ref });
		return it != copies.end() ? it->second.id : 0;
	}

	std::optional<std::pair<std::uint32_t, std::uint32_t>> BuiltPieceKey(RE::TESObjectREFR& a_ref)
	{
		MainThread::Assert("WorkshopSync::BuiltPieceKey");
		const auto id = a_ref.GetFormID();
		if (!Protocol::IsBuiltHolderRef(id) || a_ref.IsDeleted() || IsWorkbenchAnchor(&a_ref)) {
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

	std::uint32_t CopiesMade()
	{
		return scriptsAtCreate + scriptsAtFinish + copiesWithoutScripts;
	}

}
