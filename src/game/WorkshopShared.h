#pragma once

#include "game/WorkshopParts.h"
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
#include "game/StoryAliases.h"
#include "game/HookChain.h"
#include "MainThread.h"
#include "Text.h"
#include "trace/Mark.h"
#include <set>

// What the shared workshop's own files have in common (SharedWorkshop.h): the engine's functions it calls or hooks, its
// types and its state.
namespace WorkshopSync
{
	namespace Parts
	{
		extern WorkshopAudit::CellAges cellAges;  // under auditLock
		extern WorkshopAudit::Duration auditClock;  // under auditLock
		bool InBuildArea(const RE::TESObjectREFR& a_bench, const RE::NiPoint3& a_at);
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
		// Workshop::RequestScrapPlacementItem asks its scrap test only while this byte is 0 (1.11.240: the placement job,
		// 2195216, sets it to 1 when the menu's Accept on a new piece asks it to, 2195215; the placement, 2195151, 2195152 and
		// PlaceCurrentReference put it back to 0). A 1 left there turns every Scrap key away before the test, silently.
		inline constexpr REL::ID SCRAP_GATE{ 4797148 };
		// The keyword WorkshopCanScrapRef refuses a reference for. Short of it, for a reference that is no actor and no
		// inventory item (a wire), the test reads only its base: inGameFormFlags bit 0, or a MISC with components.
		inline constexpr REL::ID SCRAP_BLOCK_KEYWORD{ 4797212 };
		// TESContainer::ContainerCanHoldForm(TESBoundObject*) (+30E570): WorkshopCanScrapRef's "a thing one carries" test.
		inline constexpr REL::ID CONTAINER_CAN_HOLD_FORM{ 2193008 };
		// The engine's own finish of a placed piece (SharedWorkshop::FINISH_STEPS), each a plain function:
		inline constexpr REL::ID SET_IS_WORKSHOP_ITEM{ 2194972 };     // Workshop::SetIsWorkshopItem(TESObjectREFR&, bool, TESObjectREFR* bench)
		inline constexpr REL::ID BUDGET_REMOVE_OBJECT{ 2195108 };     // Workshop::Budget::RemoveObject(TESObjectREFR&) (an adopted piece off our budget)
		// The budget's running totals are workshop mode's globals, loaded from a workbench's actor values when workshop mode
		// is entered there (Workshop::Budget::Initialize(TESObjectREFR& bench), 2195106, +390330: the maximum triangles and draws
		// into 4797248 and 4797252, the current ones into 4797162 and 4797163, each a 32-bit integer; read in 1.11.240). AddObject
		// and RemoveObject add to the current totals and, with the current workbench set, write them to that workbench. So
		// outside workshop mode at the bench the totals are loaded first and put back after (BudgetScope), or a stale figure
		// (another settlement's, or 0 after a load) would be written onto the bench, into the host's save.
		inline constexpr REL::ID BUDGET_INITIALIZE{ 2195106 };
		inline constexpr REL::ID BUDGET_TRIANGLES{ 4797162 };
		inline constexpr REL::ID BUDGET_DRAWS{ 4797163 };
		inline constexpr REL::ID BUDGET_MAX_TRIANGLES{ 4797248 };
		inline constexpr REL::ID BUDGET_MAX_DRAWS{ 4797252 };
		inline constexpr REL::ID CALCULATE_POWER_RATING{ 2194985 };   // Workshop::CalculatePowerRating(TESObjectREFR& bench)
		// Workshop mode's current workbench (an ObjectRefHandle; null outside workshop mode): the budget, MakeReferenceStatic and
		// the snapped-power check read it. Set to the piece's workbench for the finish, and put back after (BenchScope).
		inline constexpr REL::ID CURRENT_WORKSHOP{ 4797241 };
		// Workshop mode's "new item mode" byte (+2EDEF38; Workshop::QNewItemMode is "byte == 0"): 0 only while a new piece is
		// being placed, 1 otherwise, at idle and after a load too (the rig read it so). MakeReferenceStatic reads it twice
		// (+0x133, +0x162): with 0 the piece gets InitScripts, the loaded event and its power's initial state (a new piece);
		// with 1 it is put back as a moved one. So the finish sets it to 0 for its steps and puts it back (NewItemScope); it
		// says nothing about what the host holds.
		inline constexpr REL::ID MOVING_ITEM{ 2661518 };
		// Workshop::QSource<Workshop::ItemDestroyedEvent>(): what the game's scrap notifies, which Papyrus answers by undoing
		// what it did for the piece (a settler's assignment to a bed or a crop, the workshop's counts); an adopted piece gets
		// it, so our save keeps no assignment to a reference that is the host's now.
		inline constexpr REL::ID DESTROYED_EVENT_SOURCE{ 2195286 };
		// The keyword (a BGSKeyword*) a piece stacked on another is linked to it with: the engine's drop reads the moved
		// piece's linked children under it (those standing on it follow, or are unlinked and scrapped) and clears the moved
		// piece's own link. A piece with such children is never moved for a friend, and the moved piece's own link is cleared.
		inline constexpr REL::ID STACK_KEYWORD{ 4797181 };
		// The workshop's power wire (what the wire tool strings).
		inline constexpr std::uint32_t WIRE_BASE = 0x0001D971;
		using CanScrapFn = bool (*)(RE::TESObjectREFR&, bool);
		using CanSelectFn = bool (*)(RE::TESObjectREFR&);
		using CanStoreItemFn = bool (*)();
		using ScrapFn = void (*)(RE::Workshop::ContextData&, RE::NiPointer<RE::TESObjectREFR>&, RE::BSTArray<RE::BSTTuple<RE::TESBoundObject*, std::uint32_t>>*);
		using DestroyFn = void (*)(RE::Workshop::ContextData&, RE::NiPointer<RE::TESObjectREFR>&, bool, bool, bool);  // store, only disconnect, quiet
		// What waits for the host, who is away from the settlement (WaitingOwn.h; the server's half: WaitingBuilds.h): our builds
		// told so, standing as ours meanwhile, the server's words of how each ended until our piece is here to act on, and our
		// edits and wires told so, by number. The main thread's.
		struct WaitingWord
		{
			Protocol::WaitingPiece piece;
			std::uint32_t          host = 0;
		};
		inline constexpr auto                                   WAITING_LOOK_EVERY = std::chrono::milliseconds{ 250 };
		inline constexpr std::size_t                            WAITING_PER_LOOK = 32;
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
		inline constexpr std::size_t                               MAX_HELD_BACK = 64;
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
		inline constexpr auto         HELD_BUILD_WAIT = std::chrono::seconds{ 4 };
		inline constexpr auto            GRID_NAMED_PUBLISH = std::chrono::milliseconds(250);
		extern std::uint32_t benchScopes;
		extern std::uint32_t engineBench;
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
		std::uint32_t EngineBench();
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

		// ---- State ----

		extern WorkshopResend::Heard sessionWords;  // what the session said last of each piece of others'
		extern std::uint32_t dropped;  // reports dropped with the queue full (under outLock)
		extern std::atomic<std::uint32_t> unsoundRequests;  // our requests not sent: numbers the server would refuse (PushShared)
		extern std::uint32_t reported;
		extern WorkshopApply::Counts counts;  // what other players' reports did here
		extern std::uint32_t hostsPiecesTaken;  // of those, the host's settlement's own linked pieces, taken out in full (TakeOutHostsPiece)
		extern std::atomic<std::uint32_t> worldAsked;  // a friend's game: scraps and stores of a settlement's own pieces asked of the host (AskWorld)
		extern SavedScraps::Ledger sentScraps;
		extern std::mutex auditLock;
		extern CanScrapFn originalCanScrap;
		extern CanSelectFn originalCanSelect;
		extern CanStoreItemFn originalCanStoreItem;
		extern ScrapFn originalScrapReference;
		extern DestroyFn originalDestroyItem;
		extern std::atomic<std::uint32_t> scrapKeys;  // the Scrap key's scrap test asked (the gate before it open)
		extern std::atomic<std::uint32_t> scrapKeyNo;
		extern std::atomic<std::uint32_t> grabsRefused;  // key presses only: Accept on a copy or a pending piece of ours,
		extern std::atomic<std::uint32_t> storesRefused;  // Cancel (the Store key) with a copy highlighted,
		extern std::atomic<std::uint32_t> scrapsRefused;  // and XButton (Scrap) on a copy (the host's setting off, or its scrap asked already)
		extern std::atomic<std::uint32_t> scrapsAsked;  // the scrap confirmation's Yes on a copy: asked of the host, nothing scrapped here
		extern std::atomic<std::uint32_t> storesAsked;  // the store box's Yes on a copy: asked of the host, nothing stored here
		extern std::atomic<bool> grabsCopies;
		extern std::atomic<std::uint32_t> grabsAdmitted;  // Accept on a copy let through to the engine's grab
		extern WaitingOwn::Book waitingOwn;
		extern WaitingOwn::Notices waitingNotices;
		extern WaitingOwn::Absence waitingAbsent;
		extern std::map<std::uint32_t, WaitingWord> waitingWords;  // by our piece's reference
		extern std::map<std::uint32_t, SharedWorkshop::Pending> waitingEdits;
		extern std::vector<Protocol::WorkshopRequest> waitingAgain;  // asked again after a link failure, some at a time
		extern std::uint32_t waitingCursor;
		extern std::uint32_t waitingWordCursor;
		extern Clock::time_point nextWaitingLook;
		extern std::uint32_t waitsTold;  // requests of ours told to wait
		extern std::uint32_t waitedAdopted;  // builds that waited and became the host's
		extern std::uint32_t waitedRemoved;
		extern std::uint32_t waitedGone;
		extern std::uint32_t wiresWaiting;  // wires to a piece that waits: taken off
		extern RefSet madeHere;  // our pieces adopted as copies, and our wires taken off: no grid of ours may name them
		extern HiddenCopies::Watch hiddenCopies;  // copies the workbench's scripts were told were scrapped: a mod may switch them off
		extern SharedMove::Grab grab;
		extern std::mutex grabLock;
		extern std::atomic<bool> grabPlaced;
		extern std::map<std::uint32_t, MoveAsked> movesWaiting;
		extern std::vector<std::pair<Key, Protocol::WorkshopItem>> heldBack;
		extern std::uint32_t movesAsked;
		extern std::uint32_t movesLeft;  // let go where it stood (a cancel, or put down in place): nothing sent
		extern std::uint32_t movesPutBack;  // refused, unanswered or not askable: the copy back where it stood
		extern std::uint32_t requestsSent;
		extern std::uint32_t wiresAsked;
		extern std::uint32_t wiresMixed;  // wires with one end ours and one a copy: taken off, refused
		extern std::uint32_t wiresDetached;
		extern std::uint32_t answersApplied;
		extern std::uint32_t answersRefused;
		extern std::uint32_t adoptedHere;  // our pieces that became copies of the host's
		extern std::uint32_t adoptMissing;
		extern std::uint32_t requestsResent;  // asked again after a link failure (Requests::LinkLost, Resend)
		extern std::uint32_t buildsGoneSince;  // asked again, made by the host and gone since: ours went too
		extern std::uint32_t lateLeft;  // the host made a piece kept as ours and ours changed since, its piece not withdrawn: both stand
		extern std::uint32_t withdrawsAsked;
		extern std::uint32_t withdrawn;
		extern bool hostGone;  // the server said no host's game answers (kHostAway, kOff): nothing more is asked this session
		extern std::vector<std::pair<SharedWorkshop::Pending, Key>> adoptLater;
		extern std::uint32_t adoptsDeferred;
		extern std::vector<HeldBuild> heldBuilds;
		extern std::uint32_t heldReplaced;  // the piece just placed has the ID of one that was kept back (PlacedAnew)
		extern std::uint32_t requestsHeld;
		extern std::mutex askedLock;
		extern SharedWorkshop::AskedView askedView;
		extern Clock::time_point gridNamedPublished;
		extern std::uint32_t wiresOffUncounted;  // taken off by us before they were counted: nothing taken out of the budget (Unbuild)
		extern SharedMove::HostHands hostHands;

		// ---- Functions ----

		Copy MakeCopy(const RE::ObjectRefHandle& a_handle, Clock::time_point a_at);
		void NoteCopy(const Copy& a_copy, std::uint32_t a_bench, std::uint32_t a_builder);
		bool Push(const Protocol::WorkshopItem& a_item, std::uint32_t a_handle);
		void NoteActorPiece(const RE::TESObjectREFR& a_ref, std::uint32_t a_bench, std::uint8_t a_op);
		WorkshopMove::Transform TransformOf(const RE::TESObjectREFR& a_ref);
		void SettleLater(RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_workshop);
		bool CellReadyFor(const RE::TESObjectREFR& a_ref, const SharedMove::Transform& a_to);
		SharedMove::CellStep IntoItsCell(RE::TESObjectREFR& a_ref);
		void BlockInteraction(RE::TESObjectREFR& a_copy);
		bool NoTurretActor(const RE::TESObjectREFR& a_ref);
		void ToPlayersSide(const RE::TESObjectREFR& a_ref);
		void DiscardCopy(const Copy& a_copy);
		bool HasScripts(RE::TESObjectREFR* a_ref);
		void ApplyNow(const Key& a_key, const Protocol::WorkshopItem& a_item);
		bool TakeUncounted(const RE::TESObjectREFR& a_wire);
		RE::NiPointer<RE::TESObjectREFR> PlacementRef();
		bool Held(RE::TESObjectREFR& a_ref);
		bool AdmitsCopy(const RE::TESObjectREFR& a_ref);
		std::uint32_t BenchOfCopy(const RE::TESObjectREFR& a_ref);
		bool HasStackChildren(const RE::TESObjectREFR& a_ref);
		std::vector<RE::NiPointer<RE::TESObjectREFR>> StackChildren(const RE::TESObjectREFR& a_ref);
		bool EngineNeedsRepair(RE::TESObjectREFR& a_ref);
		std::string WhyNotAdmitted(const RE::TESObjectREFR& a_ref);
		void RefusedKey(std::atomic<std::uint32_t>& a_counter, const char* a_what, const RE::TESObjectREFR& a_ref, bool a_say = true);
		void PublishAsked(Clock::time_point a_now);
		void MarkAsked(std::uint32_t a_piece, std::uint8_t a_op);
		const char* NoticeOfOp(std::uint8_t a_op);
		std::uint32_t GrabbedCopy();
		bool GrabHolds(std::uint32_t a_id);
		void ClearGrab();
		void ForgetAsked();
		bool SelectKeyHook(RE::TESObjectREFR& a_ref);
		bool StoreKeyHook();
		std::string ScrapParts(const RE::TESObjectREFR& a_ref, bool a_flag = false);
		bool ScrapKeyHook(RE::TESObjectREFR& a_ref, bool a_flag);
		std::vector<RE::NiPointer<RE::TESObjectREFR>> EndsOf(const RE::TESObjectREFR& a_wire);
		void RemoveWireFromGrids(RE::TESObjectREFR& a_wire);
		void LinkToBench(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench);
		void DetachWire(RE::TESObjectREFR& a_wire, const std::vector<RE::NiPointer<RE::TESObjectREFR>>& a_ends, RE::TESObjectREFR* a_bench);
		void NotifyDestroyed(RE::TESObjectREFR* a_bench, RE::TESObjectREFR& a_ref);
		void TakeOutHostsPiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench);
		bool StillPiece(const SharedWorkshop::Pending& a_pending, RE::TESObjectREFR& a_ref, std::uint32_t a_base);
		bool StillPiece(const SharedWorkshop::Pending& a_pending, RE::TESObjectREFR& a_ref);
		void ReportGone(const WaitingOwn::Piece& a_piece);
		void PlacedAnew(RE::TESObjectREFR& a_ref);  // (the shared workshop) what waits on a piece gone since that had its ID
		bool Adopt(const SharedWorkshop::Pending& a_pending, const Key& a_key);
		void KeepOwn(const SharedWorkshop::Pending& a_pending);
		SharedWorkshop::KeptNow KeptStateOf(std::uint32_t a_piece);  // how a piece kept as ours stands now (defined after KeepOwn)
		void WithdrawHosts(const SharedWorkshop::Pending& a_pending, const Key& a_hosts, const char* a_when);  // (defined after KeptStateOf)
		void WithdrawAnswered(std::uint32_t a_seq, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending);
		std::string PlaceText(const SharedMove::Transform& a_at);
		void PlaceCopy(RE::TESObjectREFR& a_copy, const SharedMove::Transform& a_at);
		void AnsweredMove(std::uint32_t a_seq, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending, std::uint32_t a_lacked);
		void Answered(std::uint32_t a_seq, std::uint8_t a_op, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending, const Key& a_made);
		SharedWorkshop::WireEnd WireEndOf(std::uint32_t a_id, std::uint32_t a_bench);
		std::optional<Key> EndKeyOf(std::uint32_t a_id, std::uint32_t a_bench);
		bool HandOver(RE::TESObjectREFR* a_item, RE::TESObjectREFR* a_bench);
		void WaitingGone(std::uint32_t a_id);  // (the shared workshop) a piece of ours that waited for the host is gone, and reported so
		void WaitsForHost(std::uint32_t a_seq, const SharedWorkshop::Pending& a_pending);
		void WaitingAnswered(const Protocol::WorkshopAnswer& a_answer, const WaitingOwn::Piece& a_piece);
		void WaitingEditAnswered(const Protocol::WorkshopAnswer& a_answer);
		void WaitingFrame(Clock::time_point a_now);
		void ForgetWaitingWords();
		void ForgetWaiting();
		void SettleHeld(std::uint32_t a_piece);
		void ReleaseHeld(Clock::time_point a_now, bool a_all, const char* a_why);
		void AskScrap(RE::TESObjectREFR& a_copy);
		void ScrapAcceptHook(RE::Workshop::ContextData& a_context, RE::NiPointer<RE::TESObjectREFR>& a_ref, RE::BSTArray<RE::BSTTuple<RE::TESBoundObject*, std::uint32_t>>* a_rewards);
		void AskStore(RE::TESObjectREFR& a_copy);
		std::optional<std::uint32_t> AskMove(RE::TESObjectREFR& a_copy, const Key& a_key, std::uint32_t a_bench, const SharedMove::Transform& a_from, const SharedMove::Transform& a_to);
		void GrabFrame(Clock::time_point a_now);
		bool HoldBack(const Key& a_key, const Protocol::WorkshopItem& a_item);
		void NoteGrabPlaced(const RE::TESObjectREFR* a_item);
		void AskRepair(RE::TESObjectREFR& a_copy);  // a wrecked copy's repair asked of the host (the damage mirror's section has the rest)
		void StoreAcceptHook(RE::Workshop::ContextData& a_context, RE::NiPointer<RE::TESObjectREFR>& a_ref, bool a_store, bool a_onlyDisconnect, bool a_quiet);
		bool IsReportedPiece(std::uint32_t a_id);  // ...waits as a build asked again that we had kept and reported as ours
		const char* PendingNoticeOf(std::uint32_t a_id);  // the notice for a key on a copy something is asked of already (a scrap or a store)
		UnlinkedPiece::Take LooseTarget(RE::TESObjectREFR& a_target, RE::TESObjectREFR* a_bench);
		void DropPending(const SharedWorkshop::Pending& a_pending, const char* a_when);  // a piece of ours waiting for an answer goes

		// ---- The host's side (WorkshopHosting.cpp, WorkshopRepairs.cpp) ----

		inline constexpr float                                    ADOPT_RADIUS = 4.0f;  // a copy left by an earlier session, at the same spot
		// How far from its workbench a piece may stand. The largest build area in the game (Spectacle
		// Island) reaches about 9,000 units from its bench; a piece claimed farther away is someone placing
		// things in the open world under a settlement's name.
		inline constexpr float                                     BUILD_REACH = 12000.0f;
		// Moving a piece moves the wires strung to it, but the game tells of no move of theirs: they are
		// reported again once the game has redrawn them (a moment after the move). Taken by the event sinks
		// (which may run off the game thread) under the lock, and reported by Frame.
		inline constexpr auto WIRE_SETTLE = std::chrono::milliseconds(500);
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
		inline constexpr REL::ID     SCRAP_REFERENCE{ 2195125 };
		inline constexpr REL::ID     DESTROY_ITEM{ 2195122 };
		// Workshop::FindAndRemoveHolotapeFromTerminal(TESObjectREFR&) (+39E560), void: nothing unless the reference's base is a
		// terminal; then the holotape it holds (the first item of its inventory list, else a holotape in its base's container)
		// goes to the player (TESObjectREFR::AddInventoryItem on g_PlayerCharacter, one of it). The store callback's Run calls
		// it on the piece (rcx the raw reference) just before its DestroyItem call, and Workshop::ScrapReference calls it
		// itself: so the host's store for a friend calls it first too (StorePiece), or the tape would go with the terminal.
		inline constexpr REL::ID FIND_AND_REMOVE_HOLOTAPE{ 2195190 };
		inline constexpr REL::ID     WIRE_FIRST_END{ 4797240 };  // an ObjectRefHandle: the end the wire was started at
		inline constexpr REL::ID     WIRE_TARGET{ 4797239 };     // an ObjectRefHandle: the second end the wire pick found (none: 0)
		inline constexpr REL::ID     POWER_KEYWORD{ 4797192 };   // a BGSKeyword*: the wire filter's other way to pass
		inline constexpr REL::ID BUDGET_ADD_OBJECT{ 2195107 };        // Workshop::Budget::AddObject(TESObjectREFR&)
		inline constexpr REL::ID BUDGET_SPENT{ 2194881 };  // float() (+37D6C0): the fuller of the two totals, 1 at most; workshop mode's menu builds nothing at 1
		inline constexpr REL::ID MAKE_REFERENCE_STATIC{ 2195055 };    // Workshop::MakeReferenceStatic(TESObjectREFR&)
		inline constexpr REL::ID SET_FURNITURE_USED{ 2195158 };       // Workshop::SetFurnitureUsed(TESObjectREFR&, bool)
		inline constexpr REL::ID CHECK_SNAPPED_POWER{ 2195213 };      // Workshop::CheckSnappedPowerConnections(ContextData&, TESObjectREFR&, PlacementItemData&)
		inline constexpr REL::ID PLACEMENT_DATA_CLEAR{ 2195555 };     // Workshop::PlacementItemData::Clear()
		inline constexpr REL::ID EXTRA_ADD_ITEM{ 2194996 };           // Workshop::ExtraData::AddItem(TESObjectREFR&)
		inline constexpr REL::ID ESTABLISH_TERMINAL_LINKS{ 2195102 }; // TerminalUtils::EstablishTerminalLinks(TESObjectREFR&)
		inline constexpr REL::ID UPDATE_DYNAMIC_NAVMESH{ 2201206 };   // TESObjectREFR::UpdateDynamicNavmesh(bool)
		// Workshop::Repair(TESObjectREFR&): what workshop mode's Repair runs once the cost is paid (1.11.240, read statically):
		// BGSDestructibleObjectForm::ClearDestruction and the destroyed flag cleared, the piece's ItemRepairedEvent, its "Reset"
		// animation event, PowerUtils::SetInitialState, and the recount of the workbench the piece is linked to, queued. It
		// reads the workbench off the piece, not off workshop mode: it has a caller outside the menu too.
		inline constexpr REL::ID WORKSHOP_REPAIR{ 2194899 };
		// Workshop::GetRecipe(TESObjectREFR*): the constructible object that builds a reference's base, from the engine's map
		// of them by created form; null if nothing builds it. What the Repair key's cost is read from. The map is filled by
		// Workshop::InitItemRecipeMaps from every recipe the data holds, at the game data load (MainStatus stage 2, sent by the
		// data load thread) and at each game reset, not by workshop mode (1.11.240, read statically).
		inline constexpr REL::ID WORKSHOP_GET_RECIPE{ 2194980 };
		inline constexpr REL::ID PLACED_EVENT_SOURCE{ 2195289 };      // Workshop::QSource<Workshop::ItemPlacedEvent>()
		inline constexpr REL::ID ADD_CONNECTION{ 2194998 };           // Workshop::ExtraData::AddConnection(TESObjectREFR&, TESObjectREFR&, TESObjectREFR* wire)
		// The workshop's wire shaping (+38DB50, ID 2195071; 1.11.240, read statically): (context, wire, end A, its connect node,
		// end B, its connect node). Each end's point is read from its WorkshopConnectPoints node (+38D4F0; the reference's own
		// place while it has no 3D), the wire is put at their midpoint (SetLocationOnReference), its spline set from the half
		// vector with a thickness from its length (SetBendableSplineInfo +2915A0), its 3D rebuild queued; then, with a context,
		// a check against workshop mode's placement (+38C8A0), skipped with none, and the length check (+38CED0, which also
		// writes workshop mode's wire status byte, written again by its own update each frame). Workshop::PlaceCurrentReference
		// calls it for a placed wire (+399465), and through +38DD30 for the wires of a moved piece (+39BD07).
		inline constexpr REL::ID SHAPE_WIRE{ 2195071 };
		// PowerUtils::UpdateMovingWirelessItem(TESObjectREFR&, Workshop::ExtraData&) (1.11.240, read statically): on a radiator
		// (the PowerRadiation value), GatherPotentialConnectionsAroundRadiator, and ConnectToRadiator for each receiver in its
		// range it doesn't reach yet; then, only on a receiver (ItemIsPowerReceiver), its wireless link read again (RemoveConnection,
		// UpdateWirelessConnection, PowerOff/PowerOn, SwitchLight). Run only on radiator ends that aren't receivers
		// (SharedWorkshop::GathersReceivers): the receiver half unpowers a wired light outside workshop mode.
		inline constexpr REL::ID UPDATE_MOVING_WIRELESS{ 2195088 };
		inline constexpr REL::ID CAN_PLACE{ 4797146 };
		// Workshop::SetSelectedEditItem(const ObjectRefHandle&) (+392D60): the highlight, as the general pick sets it each frame. It
		// does nothing for the piece highlighted already. For another it takes the old outline off (+378DE0, 2194804), and keeps
		// the new piece's place and angles (+30F76C0, +30F76D0) and its 3D, which the outline holds a reference to. The grab never
		// reads the place again. A cancelled grab (+397420, 2195151) puts the piece back at the place it had when it
		// was highlighted, and a drop (+397780, 2195152) tells by it whether the piece moved. A null handle is the pick's own call
		// for nothing under the crosshair.
		inline constexpr REL::ID SET_SELECTED_EDIT_ITEM{ 2195119 };
		// Workshop::QSource<Workshop::ItemMovedEvent>(): what the engine's drop of a moved piece notifies (Workshop::
		// UpdateActiveEdit, 2195152 +0x1198; RegisterForItemMoved, 2194932 +0x9, registers with it), which Papyrus answers with
		// OnWorkshopObjectMoved and our own MovedSink with the piece's report. A move made for a friend notifies it.
		inline constexpr REL::ID MOVED_EVENT_SOURCE{ 2195288 };
		struct Making
		{
			Protocol::WorkshopRequest request;
			RE::ObjectRefHandle       ref;  // a build: the piece made, waiting for its 3D (and for workshop mode to close)
			Clock::time_point         since;
		};
		// The host's wires made for friends, counted in the budget once drawn (MakeWire, CountWiresLater).
		struct WireToCount
		{
			RE::ObjectRefHandle wire;
			std::uint32_t       bench;
			Clock::time_point   since;
			WireAgain::Redraws  redraws{};
		};
		inline constexpr auto           WIRE_COUNT_GIVE_UP = std::chrono::seconds(10);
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
		Placement PlacementNow();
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
		// While a friend's request is judged and carried out: our Accept key picks nothing up meanwhile.
		struct ServingScope
		{
			ServingScope() { hostHands.Begin(); }
			~ServingScope() { hostHands.End(); }
			ServingScope(const ServingScope&) = delete;
			ServingScope& operator=(const ServingScope&) = delete;
		};
		// Friends' pieces whose scripts weren't bound when they were placed (PlacedByPlayer): looked at again each frame.
		struct Unbound
		{
			RE::ObjectRefHandle ref;
			Clock::time_point   since;
		};
		// What a piece's repair costs (each line of its recipe times fWorkshopRepairComponentMult, one at least) and how this
		// workbench would pay it (none: it can't).
		struct RepairBill
		{
			std::vector<WorkshopDamage::Cost>      cost;
			std::map<std::uint32_t, std::uint32_t> looseOf;  // each component's loose item
			std::optional<WorkshopDamage::Payment> payment;
		};

		extern std::uint32_t destroyedHere;
		extern bool answersLost;  // wsmode lose (dev): builds, wires and edits done, their answers not sent (a lost answer)
		extern SharedWorkshop::Served served;  // the builds and wires made for friends: a request asked again is answered again
		extern WaitingServed::Refusals waitedRefusals;  // what waited while we were away (WaitingServed.h), asked again and again
		extern WaitingServed::Built waitedBuilt;
		extern std::vector<Making> making;
		extern std::uint32_t requestsServed;
		extern std::uint32_t requestsRefused;
		extern std::uint32_t scrapsServed;  // our pieces scrapped for friends with the engine's own scrap
		extern std::uint32_t storesServed;  // our pieces stored for friends with the engine's own store (into our stored list)
		extern std::uint32_t movesServed;  // our pieces moved for friends (SharedMove::Move)
		extern std::uint32_t finishedHere;
		extern std::uint32_t wiresMadeHere;
		extern std::uint32_t finishSteps;
		extern bool answersHeld;  // wsmode hold (dev): requests taken, not made or answered until wsmode serve
		extern std::vector<WireToCount> wiresToCount;
		extern std::uint32_t wiresCounted;
		extern std::uint32_t wiresUncounted;  // drawn, but the budget's AddObject added nothing for them by WIRE_COUNT_GIVE_UP
		extern std::set<std::uint32_t> unopenedTold;  // workbenches the host was told to open once (a notice each)
		extern std::set<std::uint32_t> awayTold;  // players whose request came from away from its settlement (said once each, AskerAway)
		extern const RE::TESObjectREFR* removingOurs;
		extern std::vector<Unbound> placedUnbound;
		extern std::uint32_t wiresReportedAgain;  // our wires reported again for a friend's second wire

		bool CanScrap(RE::TESObjectREFR& a_ref);
		std::optional<Protocol::WireShape> WireShapeOf(const RE::TESObjectREFR& a_wire);
		void CheckWiresLater(const RE::TESObjectREFR* a_piece, const RE::TESObjectREFR* a_workshop);
		std::uint32_t CellIdOf(const RE::TESObjectREFR& a_ref);
		bool Buildable(const RE::TESBoundObject* a_base);
		bool InReach(const Protocol::WorkshopItem& a_item);
		UnlinkedPiece::Judgement JudgePiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, std::uint32_t a_base);
		std::vector<RE::NiPointer<RE::TESObjectREFR>> StackDescendants(const RE::TESObjectREFR& a_ref);
		bool InHostsHands(RE::TESObjectREFR& a_ref);
		bool HasSnappedPower(const RE::TESObjectREFR& a_ref);
		bool EngineCanStore(RE::TESObjectREFR& a_ref);
		bool EngineCanSelect(RE::TESObjectREFR& a_ref);
		void SendAnswer(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why, std::uint32_t a_made);
		void Answer(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why, std::uint32_t a_made);
		std::uint32_t OurPieceAtSpot(const Protocol::WorkshopRequest& a_request);
		void PlacedByPlayerFrame(Clock::time_point a_now);
		std::string FinishPiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, bool a_forFriend);
		std::string GatherAtRadiator(RE::TESObjectREFR& a_end, RE::Workshop::ExtraData& a_data);
		bool ShapeBetweenEnds(RE::TESObjectREFR& a_wire, RE::TESObjectREFR& a_from, RE::TESObjectREFR& a_to);
		void SayWireRefused(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why);
		bool AskerAway(const Protocol::WorkshopRequest& a_request, const RE::TESObjectREFR* a_bench);
		bool AtBench(const RE::TESObjectREFR& a_ref, const RE::TESObjectREFR& a_bench);
		SharedWorkshop::Facts FactsOf(const Protocol::WorkshopRequest& a_request);
		std::string ScrapPiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench);
		void LinkLoose(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench);
		std::uint32_t StoredCount(const RE::TESObjectREFR& a_bench, std::uint32_t a_base);
		std::string StorePiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench);
		std::string TargetText(const SharedMove::Target& a_target);
		SharedMove::MoveFacts MoveFactsOf(const Protocol::WorkshopRequest& a_request, bool a_atBench);
		std::string MovePiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, const SharedMove::Transform& a_to);
		void LogMoveRefused(const Protocol::WorkshopRequest& a_request, const SharedMove::MoveFacts& a_move);
		void AnswerRepair(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why);
		RE::BGSConstructibleObject* RecipeOf(RE::TESObjectREFR& a_piece);
		void TakeRepair(const Protocol::WorkshopRequest& a_request);
		float RepairMult();
		RepairBill BillOf(const RE::BGSConstructibleObject& a_recipe, RE::TESObjectREFR& a_bench);
		void ServeRepair(const Protocol::WorkshopRequest& a_request);
		void MakeRequests(Clock::time_point a_now);
		void CountWiresLater(Clock::time_point a_now);

		// ---- The rest in files of its own (WorkshopSaved, Making, Walks, Compare, Picks, Figures, BenchUse, Dev) ----

		inline constexpr auto                BURIED_LOOK_INTERVAL = std::chrono::seconds(1);
		inline constexpr std::size_t             MAX_BAD_ANCHORS_WARNED = 64;
		// Workshop::WorkshopCanScrapRef(TESObjectREFR&, bool): whether workshop mode lets a player scrap
		// the reference. Not one with the keyword that blocks scrapping; one whose base has a scrap
		// recipe, or a misc item with components. The bool is false in the game's own scrap check
		// (Workshop::CanScrapPlacementRef), which lets loose weapons, armor and misc items through.
		inline constexpr REL::ID CAN_SCRAP_REF{ 0, 0, 2194959 };
		// When a piece Create makes starts its scripts (OnInit, OnLoad, its power, activate and damage events).
		enum class Scripts
		{
			kByData,    // a copy of another game's piece: not started if its base carries only the bookkeeping script (CopyScripts)
			kAtFinish,  // the host's piece built for a friend: started once by the finish (FinishPiece), as the workshop starts one
		};
		void SayRefused(std::string_view a_whose, std::uint32_t a_ref, std::uint32_t a_base, std::uint32_t a_bench, PieceRefusals::Why a_why, std::string_view a_what);
		RE::TESObjectCELL* CellFor(const Protocol::WorkshopItem& a_item);
		bool SpotAttached(const Protocol::WorkshopItem& a_item);
		WorkshopCells::Where WhereOf(const Protocol::WorkshopItem& a_item);
		WorkshopCells::Where WhereScrapped(const Protocol::WorkshopItem& a_item);
		void MoveTo(const Copy& a_copy, const Protocol::WorkshopItem& a_item);
		void MoveAcross(const Copy& a_copy, const Protocol::WorkshopItem& a_item);
		bool HoldsItems(RE::TESObjectREFR* a_ref);
		void Remove(Copy& a_copy, const char* a_why);
		RE::TESObjectREFR* FindExisting(const Protocol::WorkshopItem& a_item);
		bool CopyAt(const Protocol::WorkshopItem& a_item);
		void RefuseAnchor(const Protocol::WorkshopItem& a_item, const RE::TESObjectREFR* a_anchor);
		WorkshopApply::Placeable CanPlace(const Protocol::WorkshopItem& a_item);
		std::optional<Copy> Create(const Protocol::WorkshopItem& a_item, Scripts a_scripts = Scripts::kByData);
		bool ScrapWorldRef(const Protocol::WorkshopItem& a_item);
		bool WorldPieceEditApplies(const Protocol::WorkshopItem& a_item, RE::TESObjectREFR& a_bench, bool a_move);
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
		inline constexpr auto CELL_LOOK_INTERVAL = std::chrono::seconds(1);
		struct AttachedCell
		{
			std::uint32_t        id;
			WorkshopCells::Where where;
		};
		// What links a build-area volume (a primitive) to its workbench: the form of the default object
		// WorkshopLinkedPrimitiveKeyword, as Workshop::IsLocationWithinBuildableArea reads it.
		inline constexpr REL::ID BUILD_AREA_KEYWORD{ 0, 0, 4797312 };
		std::uint32_t SpaceOf(const RE::TESObjectCELL* a_cell);
		bool IsBench(RE::TESObjectREFR* a_ref);
		const char* WhyNotScrapped(RE::TESObjectREFR* a_ref);
		RE::TESObjectCELL* CellOf(const SavedScraps::Cell& a_cell);
		WorkshopCleared::Workshop ClearedWorkshop();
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
		// The two picks of Workshop::UpdateForegroundReferenceJob that ask Workshop::IsInteractionBlocked (2195179: the
		// reference has WorkshopBlockInteractionKeyword) at +0x4FA (a 5-byte call, the reference in rcx): the general pick
		// (+3ABF60; what E, Store, Scrap and the wire's first end act on) and the wire pick (+3AB130; the wire's second end).
		// The third, the snap magnet (2195313), is left as it is: a copy is never snapped to.
		inline constexpr REL::ID     PICK_GENERAL{ 2195314 };
		inline constexpr REL::ID     PICK_WIRE{ 2195312 };
		inline constexpr REL::ID     IS_INTERACTION_BLOCKED{ 2195179 };
		inline constexpr std::size_t PICK_BLOCKED_CALL = 0x4FA;
		// Workshop::CanStoreRef(TESObjectREFR&) (+39F0A0), asked by Workshop::CanStorePlacementItem (+384BD0, which the menu's
		// button hints ask every frame, and the Cancel key once) at +0x80 and by Workshop::RequestStorePlacementItem (+3853F0) at
		// +0x8E. Both refuse a copy silently: the key's refusal is counted and said where the menu asks (MENU_STORE_CALL).
		inline constexpr REL::ID     CAN_STORE_PLACEMENT_ITEM{ 2194963 };
		inline constexpr REL::ID     REQUEST_STORE_PLACEMENT_ITEM{ 4477212 };
		inline constexpr REL::ID     CAN_STORE_REF{ 2195195 };
		inline constexpr std::size_t CAN_STORE_CALL = 0x80;
		inline constexpr std::size_t REQUEST_STORE_CALL = 0x8E;
		// Workshop::WorkshopCanScrapRef(TESObjectREFR&, bool) (CAN_SCRAP_REF above), asked by Workshop::CanScrapPlacementRef(bool)
		// (+39E830, the Scrap button: the hints ask it every frame) at +0x188, refused silently, and by
		// Workshop::RequestScrapPlacementItem (+385310; only the menu's XButton calls it) at +0x85, refused, counted and said.
		// Its other callers (the general filter, the navmesh) are left alone: a copy must pass the general filter.
		inline constexpr REL::ID     CAN_SCRAP_PLACEMENT_REF{ 2195192 };
		inline constexpr REL::ID     REQUEST_SCRAP_PLACEMENT_ITEM{ 2194966 };
		inline constexpr std::size_t CAN_SCRAP_CALL = 0x188;
		inline constexpr std::size_t REQUEST_SCRAP_CALL = 0x85;
		// The engine's scrap confirmation (ExamineConfirmMenu, opened by Workshop::RequestScrapRef with the rewards worked out
		// from the piece's recipe) runs Workshop::RequestScrapCallback::OnAccept (+3C19C0) on Yes, which calls
		// Workshop::ScrapReference(ContextData&, NiPointer<TESObjectREFR>&, BSTArray<BSTTuple<TESBoundObject*, uint>>* rewards)
		// (+393F30) at +0x107 (a 5-byte call). For a copy of the host's piece that call becomes a request of the host
		// (ScrapAcceptHook); the rest of OnAccept (the menu's "ItemScrapped", the sound, back to the selected recipe) runs as the
		// engine wrote it, harmless. The host's own game scraps for a friend with the same function, a null rewards pointer
		// (the engine then works the yield out itself; an empty array would give nothing), inside the bench and budget scopes.
		inline constexpr REL::ID     SCRAP_ACCEPT{ 2195603 };
		inline constexpr std::size_t SCRAP_ACCEPT_CALL = 0x107;
		// The engine's store confirmation (a plain yes/no message box, MessageMenuManager::CreateYesNoMessage, opened by
		// Workshop::RequestStorePlacementItem once CanStoreRef passed the piece) runs Workshop::RequestStoreCallback's Run (+3B8180,
		// the callback's vtable[1], the button in dl: only 0, Yes, goes on) which calls Workshop::DestroyItem(ContextData&,
		// NiPointer<TESObjectREFR>&, bool store, bool onlyDisconnect, bool quiet) (+393220) at +0xDE (a 5-byte call: rcx the
		// callback's ContextData copy at +0x18, rdx a local NiPointer of the piece, r8b 1, r9d 0, [rsp+20h] 0; nothing of rax read
		// after). For a copy of the host's piece that call becomes a request of the host (StoreAcceptHook); the rest of Run (the
		// placement handle cleared, back to the selected recipe) runs as the engine wrote it, harmless. The host's own game stores
		// for a friend with the same function (store, not only disconnecting, quiet) inside the bench and budget scopes.
		inline constexpr REL::ID     STORE_ACCEPT{ 2195501 };
		inline constexpr std::size_t STORE_ACCEPT_CALL = 0xDE;
		// Workshop::ExtraData::UseDeletedItem(TESObjectREFR&) (+388950): takes one of the reference's base off the workbench's stored
		// list (the entry removed at 0), as placing a piece from the store does; true when it found one. The dev stand-in for
		// placing a stored piece back (wsstored <bench> use <ref>), nothing else.
		inline constexpr REL::ID USE_DELETED_ITEM{ 2195009 };
		// The grab. Workshop::SetSelectedEditItem (2195119) is not it: the general pick calls it every frame for whatever the
		// crosshair is on (the highlight; workshop mode's placement item, PLACEMENT_ITEM, is that piece at idle), and a copy must
		// be highlighted to be wired. The menu's user event handler (+B2C170) grabs on Accept: with no new piece and nothing held,
		// it asks Workshop::WorkshopCanSelectRef(TESObjectREFR&) (+384880; a hash list of bases the player may never move,
		// which a copy passes) of the highlighted piece at +0x148D, and only then repairs it (RequestRepairItem) or picks it up
		// (UpdateActiveEdit, the ItemGrabbedEvent). Refused there, counted and said. Workshop::CanSelectPlacementRef (+384CD0, the
		// Move button's hint, every frame) asks it at +0x80: refused silently.
		inline constexpr REL::ID     WORKSHOP_MENU_EVENT{ 2224981 };
		inline constexpr REL::ID     WORKSHOP_CAN_SELECT_REF{ 2194958 };
		inline constexpr REL::ID     CAN_SELECT_PLACEMENT_REF{ 2194964 };
		inline constexpr std::size_t MENU_SELECT_CALL = 0x148D;
		inline constexpr std::size_t CAN_SELECT_CALL = 0x80;
		// The menu's Cancel with nothing held and not placing a new piece asks Workshop::CanStorePlacementItem() at +0xA5B, and
		// stores the highlighted piece when it may (else workshop mode's own Cancel): the Store key's one call, where its
		// refusal of a copy is counted and said.
		inline constexpr std::size_t MENU_STORE_CALL = 0xA5B;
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
		inline constexpr REL::ID     FOREGROUND_JOB{ 2194909 };
		inline constexpr std::size_t FOREGROUND_PICK_CALL = 0x46;
		inline constexpr REL::ID     FIND_BODY_REF{ 2208693 };
		inline constexpr std::size_t PICK_HIT_CALL = 0x469;
		inline constexpr REL::ID     GENERAL_FILTER{ 2195585 };
		inline constexpr std::size_t PICK_FILTER_CALL = 0x511;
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
		inline constexpr std::size_t FOREGROUND_WIRE_CALL = 0xCC;
		inline constexpr REL::ID     WIRE_FILTER{ 2195584 };
		// The cast's hits, read for the pick watch once sorted: the collector (hknpAllHitsCollector) holds them at +0x20 and
		// their count at +0x28; each is a hknpCollisionResult of 0x60 bytes: the hit's position in havok units at +0x00, the
		// fraction of the cast at +0x20, the body id at +0x40 and its shape's collision filter info at +0x4C (the layer in its
		// low seven bits), as the pick's loop reads them.
		inline constexpr REL::ID     PICK_SORT{ 2256236 };
		inline constexpr std::size_t PICK_SORT_CALL = 0x3ED;
		inline constexpr std::size_t CAST_HITS = 0x20;
		inline constexpr std::size_t CAST_COUNT = 0x28;
		inline constexpr std::size_t CAST_STRIDE = 0x60;
		inline constexpr std::size_t CAST_FRACTION = 0x20;
		inline constexpr float       CAST_REACH = 600.0f;  // the cast's length (the constant at +2483E54): a fraction of it is a distance
		inline constexpr std::size_t CAST_BODY = 0x40;
		inline constexpr std::size_t CAST_FILTER = 0x4C;
		using IsBlockedFn = bool (*)(RE::TESObjectREFR&);
		using CanStoreFn = bool (*)(RE::TESObjectREFR&);
		using UseDeletedFn = bool (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&);
		using GeneralPickFn = void (*)(void*, RE::Workshop::ContextData&, bool);  // the pick's lambda, the context, "general"
		using FindBodyRefFn = RE::TESObjectREFR* (*)(void*, std::uint32_t);      // hknpBSWorld&, hknpBodyId (four bytes, by value)
		using GeneralFilterFn = bool (*)(void*, RE::TESObjectREFR&);
		using PickSortFn = void (*)(void*);                                       // the cast's collector

		extern std::uint32_t refound;  // copies found again under their ID, their handle naming nothing (Live)
		extern std::uint32_t recordsDropped;  // references of ours gone with their record of changes dropped (Bury)
		extern std::uint32_t recordsNone;
		extern std::uint32_t recordsKept;
		extern std::uint32_t recordsPersistent;
		extern std::uint32_t basesDropped;  // runtime bases of buried actors (a templated turret's) whose record went with the actor's (WorkshopApply::DropsBaseRecord)
		extern std::uint32_t reburied;  // buried ones found back alive and buried again
		extern std::uint32_t reburyGivenUp;
		extern Clock::time_point nextBuriedLook;
		extern bool inSession;  // welcomed, and not left since: a link failure stays in it (under outLock)
		extern std::uint32_t editsResent;  // our reports sent again
		extern std::uint32_t editsOvertaken;
		extern WorkshopApply::Twins<Key> twins;  // reports another friend's copy stands for (WorkshopApply::TwinOf)
		extern std::uint32_t worldScrapped;  // pieces of the world itself (a settlement's junk) scrapped by someone else
		extern std::uint32_t anchorRefused;  // named something that is no workbench here as their workbench
		extern std::uint32_t scrapRefused;  // scraps of the world refused: not junk workshop mode scraps, or outside the build area
		extern std::unordered_set<std::uint32_t> scrapsDeferred;
		extern UnlinkedPiece::HeldScraps scrapsHeld;
		extern std::unordered_set<std::uint32_t> badAnchorsWarned;
		extern std::uint32_t itemsRescued;  // copies of containers that held what we kept in them, emptied into our inventory first
		extern std::uint32_t itemsHandedOn;
		extern std::unordered_set<std::uint32_t> stockedBases;  // container bases refused for what they hold (logged once each)
		extern std::uint32_t unplaceable;  // reports of a base we don't have, or that workshop mode doesn't build
		extern std::uint32_t scriptsAtCreate;  // pieces Create made with their scripts started there (a copy whose base runs some)
		extern std::uint32_t scriptsAtFinish;  // the host's pieces for a friend, made with their scripts left to the finish
		extern std::uint32_t copiesWithoutScripts;  // copies made with none started: only the bookkeeping script (CopyStartsScripts)
		extern std::unordered_set<std::uint32_t> inertBases;  // those copies' bases (logged once each)
		extern std::unordered_set<std::uint32_t> unplaceableBases;  // logged once each
		extern std::int64_t applyUsMax;  // the longest frame's placing, in microseconds
		extern WorkshopAudit::Audit audit;  // under auditLock
		extern std::optional<std::chrono::steady_clock::time_point> lastAuditFrame;  // under auditLock
		extern std::uint32_t reportedUnheard;  // ever: past the cap (under reportedLock)
		extern PieceRefusals::Gate refusals;  // under refusalsLock
		extern std::uint32_t settledAgain;
		extern WireAgain::Unshaped unshapedWires;
		extern std::uint32_t unshapedTold;
		extern std::uint32_t putBack;  // pieces drawn where they stand again (WorkshopSettle::PutBack)
		extern std::atomic<std::uint32_t> eventsPosted;  // workshop events that came off the main thread, their work posted
		extern std::atomic<std::uint32_t> eventsDropped;
		extern std::uint32_t wiresDrawn;
		extern bool blockCopies;  // dev (wspower block off): copies can be picked, to try the repair
		extern std::uint32_t copiesBlocked;
		extern SavedCopies::Book savedCopies;  // the loaded save's, not settled yet (main thread)
		extern std::mutex savedCopiesLock;
		extern std::vector<SavedCopies::Entry> savedCopiesRead;  // the record a load read, until the load's end takes it (under the lock)
		extern std::vector<std::uint8_t> savedCopiesRecord;  // the record for the save under way, made before it (under the lock)
		extern Clock::time_point nextSavedCopiesLook;
		extern std::atomic<std::int64_t> claimInputAt;
		extern std::set<std::uint32_t> attachedCells;  // the cells attached at the last look
		extern SavedScraps::Walk<WalkEngine> walk;
		extern Clock::time_point lastSend;  // when the walk's reports last had their turn
		extern std::uint32_t builtWorld;  // the worldspace whose persistent cell was looked over
		extern std::uint32_t benchWorld;  // the worldspace whose persistent cell was looked over for workbenches
		extern std::atomic<std::uint32_t> craftingAtCopies;  // gathers at a copy of a friend's station, read from our workbench
		extern std::atomic<std::uint32_t> craftingUnbenched;
		extern IsBlockedFn originalIsBlocked;
		extern CanStoreFn originalCanStore;
		extern GeneralPickFn originalGeneralPick;
		extern FindBodyRefFn originalFindBodyRef;
		extern GeneralFilterFn originalGeneralFilter;
		extern GeneralPickFn originalWirePick;
		extern GeneralFilterFn originalWireFilter;
		extern PickSortFn originalPickSort;
		extern bool picksInstalled;
		extern std::atomic<std::uint32_t> wirePickRuns;  // the wire pick's calls (each frame the placement item is a wire)
		extern std::atomic<std::uint32_t> wireTargets;
		extern std::atomic<std::uint32_t> wireFilterCopyNo;  // copies the wire filter refused (the first few logged, with why)
		extern std::atomic<std::uint32_t> wireFilterCopyYes;
		extern std::atomic<std::uint32_t> pickRuns;  // the general pick's calls (each frame workshop mode is up and idle)
		extern std::atomic<std::uint32_t> pickCopyHits;  // ray hits on a copy (a body of one, whatever came of it)
		extern std::atomic<std::uint32_t> pickCopyRefused;
		extern std::atomic<std::uint32_t> filterAdmitted;  // admitted copies the general filter refused, admitted at its call
		extern std::atomic<std::uint32_t> filterOtherBench;
		extern std::atomic<std::uint32_t> standInsPassed;  // hits on a friend's stand-in, passed by as the player (either pick)
		extern std::optional<bool> sharedDev;  // wsmode: the rule forced on or off
		extern std::atomic<bool> admitsCopies;  // the hooks' gate: the rule on, in a session, not the host (set each frame)
		extern std::atomic<std::uint32_t> picksAdmitted;  // the pick test let a copy through (every frame the crosshair is on one)
		extern std::atomic<std::uint32_t> scrapAllRefused;  // the console's ScrapAll refused (InstallScrapAll: a friend's game in a session)
		extern std::atomic<std::uint32_t> scrapAllRun;
		extern std::uint32_t hiddenShown;
		extern std::uint32_t answersLate;  // no answer in ANSWER_WAIT: taken as refused
		extern std::uint32_t answersUnknown;  // answers to no request of ours
		extern std::uint32_t straysFound;  // in-session pieces of ours a grid still named (AuditStrays)
		extern std::uint32_t requestsReasked;
		extern std::uint32_t answersLateAdopted;  // applied answers that came after ANSWER_WAIT: adopted all the same
		extern std::uint32_t answeredAtSpot;  // (the host) a build asked with no memory of it, whose piece of ours stood at its spot: answered with it
		extern std::uint32_t answeredAgain;
		extern std::uint32_t buildsTakenBack;
		extern std::uint32_t wiresCountedAtRemoval;
		extern WorkshopNumbers::Reporter numbersReporter;  // the host's game: what the session was told
		extern WorkshopNumbers::Announcer numbersAnnouncer;  // a friend's game: the line said on entering workshop mode
		extern bool numbersServed;  // the host's game told figures this session

		void TakeReported();
		void ShapeWire(RE::TESObjectREFR& a_ref, const Protocol::WireShape& a_shape);
		void MendWire(RE::TESObjectREFR& a_ref);
		bool SafeToDelete(RE::TESObjectREFR& a_ref, Clock::time_point a_now, Clock::duration a_age);
		void LookAtSavedCopies(Clock::time_point a_now, bool a_mayClaim, bool a_inSession);
		void LookAtBuried(Clock::time_point a_now, bool a_cellsAttached);
		std::string WhyNoTurret(const RE::TESBoundObject& a_base);
		bool ComesStocked(const RE::TESBoundObject* a_base);
		void TryPendingNear(const WorkshopCells::Where& a_cell);
		void TryPendingScrapsIn(std::uint32_t a_cell);
		std::vector<AttachedCell> NewlyAttachedCells(std::vector<WorkshopCells::Where>* a_all = nullptr);
		bool CellLooked(std::uint32_t a_cell);  // the cell look has seen this cell attached (defined with it, below)
		RemoteEdits::BuildArea BuildAreaState(const RE::TESObjectREFR& a_bench);
		void OfferAndReportBuilt(const std::vector<std::uint32_t>& a_cells);
		void AuditFrame(Clock::time_point a_now);
		void CompareFrame(Clock::time_point a_now, bool a_host);
		void ClearWalk();
		void QueueWalks(const std::vector<AttachedCell>& a_fresh);
		void WalkAndSend(Clock::time_point a_now, bool a_host);
		void NoteBenches(const std::vector<AttachedCell>& a_fresh);
		bool InHand(std::uint32_t a_handle);  // the piece held, or the ghost of a new one
		bool IsStandIn(RE::TESObjectREFR& a_ref);
		void NumbersFrame(Clock::time_point a_now);
	}
}
