#include "game/Storage.h"

#include "MainThread.h"
#include "Text.h"
#include "game/Drops.h"
#include "game/EnableParents.h"
#include "game/Equipment.h"
#include "game/FirstLook.h"
#include "game/GearRecord.h"
#include "game/GearStacks.h"
#include "game/Gifts.h"
#include "game/Hud.h"
#include "game/ItemCopies.h"
#include "game/LootScope.h"
#include "game/LootSync.h"
#include "game/OpenMenus.h"
#include "game/Perf.h"
#include "game/QuickList.h"
#include "game/QuickLooks.h"
#include "game/SaveGuard.h"
#include "game/StashWorld.h"
#include "game/StorageDev.h"
#include "game/StorageGuard.h"
#include "game/StorageRecord.h"
#include "game/SupplyLines.h"
#include "game/HookChain.h"
#include "game/WorkshopSync.h"
#include "game/WorldSync.h"
#include "net/Session.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstring>
#include <format>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Storage
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using StorageView::Keeper;

		// The host's scan: how often, how far from our player, and how many it lists at most each time (a settlement's
		// many boxes go over a few scans rather than in one frame).
		constexpr auto  SCAN_INTERVAL = std::chrono::seconds{ 2 };
		constexpr float SCAN_RADIUS = 8192.0f;
		constexpr int   LIST_PER_SCAN = 16;
		// A container the scan found not to be storage is looked at again after this (a settlement taken, a home bought).
		constexpr auto  NOT_STORAGE_FOR = std::chrono::seconds{ 30 };
		// The host's look for kept workbenches whose settlement is no longer its player's (ReleaseLost): this often. Two
		// looks in a row give one back.
		constexpr auto  LOST_INTERVAL = std::chrono::seconds{ 5 };

		struct Counts
		{
			std::uint32_t refusedOwn = 0;   // inventory changes OwnGear refused (must stay 0)
			std::uint32_t listFailed = 0;   // the host's listings put off (the ledger still asking)
			std::uint32_t firstLooks = 0;   // inventories made for the host's listing (MakeInventory)
			std::uint32_t unsentSeen = 0;   // our reports the session's numbering couldn't carry (Unsent)
			std::uint32_t released = 0;     // the host's workbenches given back (their settlement no longer our player's)
			std::uint32_t gearOdd = 0;      // weapons and armor our game made as another kind than asked for
			std::uint32_t gearTooFull = 0;  // listings that weren't made, as a container holds more kinds than one has room for
			std::uint32_t gearUnsaid = 0;   // messages and listings that didn't go, as a weapon or armor in them has no number
		} counts;

		thread_local bool applying = false;

		struct Guard
		{
			Guard() { applying = true; }
			~Guard() { applying = false; }
			Guard(const Guard&) = delete;
			Guard& operator=(const Guard&) = delete;
		};

		// ---- the host's workbench (Storage.h) ----

		// What reads a workbench straight: workshop mode, or a crafting menu.
		enum class BenchMenu : std::uint8_t
		{
			kNone,
			kWorkshop,
			kCrafting,
		};

		// The crafting menus: each a WorkbenchMenuBase, whose gather reads a settlement's workbench. The robot workbench's,
		// Automatron's RobotModMenu, is an ExamineMenu (RTTI: RobotModMenu : ExamineMenu : WorkbenchMenuBase) with the same
		// gather.
		constexpr std::array<OpenMenus::Menu, 4> CRAFTING_MENUS{ OpenMenus::Menu::kExamine, OpenMenus::Menu::kCooking, OpenMenus::Menu::kPowerArmorMod,
			OpenMenus::Menu::kRobotMod };
		// A crafting menu's workbench is looked for this long after it opens (its gather may not have run yet).
		constexpr auto CRAFTING_LOOK_FOR = std::chrono::seconds{ 2 };
		// A view of the host's workbench that couldn't open (our moves not settled yet, the host's copy stale) is tried again
		// after this, doubled each time it fails, up to BENCH_RETRY_MAX.
		constexpr auto BENCH_RETRY = std::chrono::seconds{ 5 };
		constexpr auto BENCH_RETRY_MAX = std::chrono::seconds{ 60 };

		struct Bench
		{
			BenchMenu         menu = BenchMenu::kNone;
			std::uint32_t     id = 0;  // the workbench it reads (0: none found, or none)
			// The workbenches the host's supply lines link to it whose views show the true copy with it (SupplyLines.h), in
			// the host's order, and which of them to view when (a few, one at a time, each backing off when refused).
			std::vector<std::uint32_t> supply;
			SupplyLines::Views         supplyViews;
			Clock::time_point openedAt{};
			Clock::time_point retryAt{};
			Clock::duration   backoff = BENCH_RETRY;
			bool              refresh = false;  // what our copy holds changed: the engine's own container is filled again
			// The host's game: the other kept workbenches a friend changed since the last frame. Those our supply lines link
			// to this one are in its list too, far or near, so it is filled again (SupplyLines::HostListChanged).
			std::vector<std::uint32_t> hostChanged;
		} bench;  // main thread

		std::atomic<bool> hostingOn{ false };  // the host's game, with the rule on (KeepsTrueCopies)
		std::mutex                        benchesLock;
		std::unordered_set<std::uint32_t> benches;  // workbenches kept for the session (WatchesBench)
		std::uint32_t                     listingNow = 0;  // the container our game is listing (SharedBench), main thread

		thread_local int scripted = 0;  // inside a script's AddItem or RemoveItem

		// ---- the host's supply lines (SupplyLines.h) ----

		// The host's game tells the session which workbenches its supply lines link to each it keeps, this often at most.
		constexpr auto        LINKS_INTERVAL = std::chrono::seconds{ 10 };
		// 1.11.240: the calls to Workshop::AddOtherContainers (2195029, +38A140) the engine's gathers make: in
		// Workshop::CollectLinkedWorkshopContainers (workshop mode's list, a build's takes, the settlement's resource counts)
		// and in the crafting menus' gather (2224943, +B28540; CraftingWorkshop.h), each `E8` to it.
		constexpr REL::ID     ADD_OTHER_CONTAINERS{ 2195029 };
		constexpr REL::ID     COLLECT_LINKED{ 2195116 };  // Workshop::CollectLinkedWorkshopContainers (+392130)
		constexpr std::size_t COLLECT_LINKED_CALL = 0x178;
		constexpr REL::ID     CRAFTING_GATHER{ 2224943 };
		constexpr std::size_t CRAFTING_GATHER_CALL = 0x426;
		constexpr REL::ID     FIND_LOCATION_WITH_KEYWORD{ 2199627 };  // BGSLocation::FindLocationWithKeyword(BGSKeyword*) (+49D730)
		constexpr REL::ID     SETTLEMENT_KEYWORD{ 4797293 };          // the keyword the engine finds a workshop's settlement location by (Workshop::FindLocation)
		constexpr std::size_t CALL_STUB = 14;                         // what a write_call<5> takes of the trampoline (both calls share it)

		using ContainerList = RE::BSScrapArray<RE::NiPointer<RE::TESObjectREFR>>;
		using AddOthersFn = void (*)(ContainerList&, RE::BGSLocation*, bool);
		AddOthersFn originalAddOthers = nullptr;  // set once the calls are hooked

		SupplyLines::Reporter reporter;   // the host's game: main thread
		SupplyLines::Heard    heard;      // a friend's game: main thread
		Clock::time_point     linksAt{};  // the host's game's last look at its supply lines

		// What the engine's gather is to find for the settlement our viewed workbench is in: the workbenches the host's supply
		// lines link to it. Set on the main thread, read by the gather on whichever thread runs it.
		std::mutex                 gatherLock;
		RE::BGSLocation*           gatherAt = nullptr;
		std::vector<std::uint32_t> gatherSupply;
		std::atomic<std::uint32_t> gathered{ 0 };  // gathers that found the host's supply lines

		// The settlement location a workbench is in, as the engine finds a workshop's (Workshop::FindLocation: its current
		// location's ancestor with the settlement keyword).
		RE::BGSLocation* SettlementOf(const RE::TESObjectREFR* a_ref)
		{
			static REL::Relocation<RE::BGSKeyword**>                                    keyword{ SETTLEMENT_KEYWORD };
			static REL::Relocation<RE::BGSLocation* (*)(RE::BGSLocation*, RE::BGSKeyword*)> find{ FIND_LOCATION_WITH_KEYWORD };
			const auto                                                                  location = a_ref ? a_ref->GetCurrentLocation() : nullptr;
			return location && *keyword ? find(location, *keyword) : nullptr;
		}

		void SetGather(RE::BGSLocation* a_at, std::vector<std::uint32_t> a_supply)
		{
			std::scoped_lock l{ gatherLock };
			gatherAt = a_supply.empty() ? nullptr : a_at;
			gatherSupply = std::move(a_supply);
		}

		struct LocalMove
		{
			std::uint32_t container = 0;
			std::uint32_t item = 0;
			std::int32_t  count = 0;
		};
		constexpr std::size_t  MAX_LOCAL = 1024;
		std::mutex             localLock;
		std::vector<LocalMove> localInbox;
		// Our player's own things the engine used up in workshop mode at a friend's workbench we view (WorldSync's
		// ContainerWatcher, any thread): maybe a build's, returned if the build is taken back
		// (StorageView::Client::PlayerUsed). Under localLock.
		struct PlayerUse
		{
			std::uint32_t item = 0;
			std::int32_t  count = 0;
		};
		std::vector<PlayerUse> usedInbox;
		std::atomic<bool>      buildsFromBench{ false };  // workshop mode reads a friend's workbench we view (set each frame)
		std::atomic<bool>      tracing{ false };  // the dev channel's `storage trace on`

		void NoteBench(std::uint32_t a_id)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			if (ref && WorkshopSync::IsWorkbenchAnchor(ref)) {
				std::scoped_lock l{ benchesLock };
				benches.insert(a_id);
			}
		}

		void ForgetBenches()
		{
			std::scoped_lock l{ benchesLock };
			benches.clear();
		}

		// An item an inventory holds (ItemCopies::InventoryObject): a friend's move names nothing else.
		RE::TESBoundObject* Object(std::uint32_t a_item)
		{
			return ItemCopies::InventoryObject(a_item);
		}

		std::int64_t CountIn(RE::TESObjectREFR* a_ref, RE::TESBoundObject* a_object)
		{
			return a_ref && a_object ? static_cast<std::int64_t>(a_ref->GetInventoryObjectCount(a_object)) : 0;
		}

		RE::TESObjectREFR* Ref(std::uint32_t a_id)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			return ref && !ref->IsDeleted() ? ref : nullptr;
		}

		// ---- the one pile (StashWorld.h) ----

		// The game's change flag for an inventory that anything was put in or taken from (1.11.240: AddInventoryItem +502C70 and the
		// removes +500760, +500BA0 set it through AddChange; the list made from the container's base, +512240, doesn't). Kept in the
		// save.
		constexpr std::uint32_t INVENTORY_CHANGED = 0x20;

		StashWorld::Later                    stashLater;   // main thread, as all of these
		StashWorld::Untouched                untouched;
		StashWorld::Mirrored                 mirrored;     // what the session put into our own copies
		std::vector<std::uint32_t>           playedAs;     // the characters our world was played as
		std::optional<Protocol::WorldOrigin> hostOrigin;   // what the host's world was made from
		std::optional<Protocol::WorldOrigin> toldOrigin;   // what we told this session of ours
		std::optional<bool>                  devRelated;   // the dev channel's `storage related`

		bool InventoryChanged(RE::TESObjectREFR* a_ref)
		{
			return !a_ref || (EnableParents::ChangeFlags(a_ref) & INVENTORY_CHANGED) != 0;  // (not known: every flag is set)
		}

		Protocol::WorldOrigin OwnOrigin() { return { Drops::WorldKey(), playedAs }; }

		RE::TESObjectREFR* Player()
		{
			return RE::PlayerCharacter::GetSingleton();
		}

		bool                    tooFullSaid = false;  // our player was told once that a container is too full to share (TooManyKinds)
		std::set<std::uint32_t> gearOdd;  // kinds of weapons and armor our game makes something else of (MakeGear): never asked of it again

		// One of a_entry's class into an inventory. Whether it is there. Our game may make another kind of it (a mod that brings another):
		// a_exact, it goes again, and false; else it stays, as it is our player's own and there is no other.
		bool MakeGear(RE::TESObjectREFR* a_ref, std::uint32_t a_number, const GearStacks::Entry& a_entry, bool a_exact)
		{
			const auto id = a_ref->GetFormID();
			const auto before = Gifts::AllStacks(id, a_entry.base).value_or(std::vector<GearStacks::Stack>{});
			if (!Drops::AddOneTo(a_ref, GearStacks::ItemOf(a_entry))) {
				return false;
			}
			const auto after = Gifts::AllStacks(id, a_entry.base).value_or(std::vector<GearStacks::Stack>{});
			if (GearStacks::CountOf(after, a_entry) > GearStacks::CountOf(before, a_entry)) {
				return true;
			}
			const auto moved = GearStacks::Compare(before, after, a_entry.base, 1);
			if (!moved.agrees) {
				return false;  // nothing came
			}
			++counts.gearOdd;
			if (gearOdd.insert(a_number).second) {
				REX::WARN("Storage: our game makes another kind of weapon or armor {:08X} than asked for: the session's aren't shown", a_entry.base);
			}
			if (!a_exact) {
				return true;
			}
			if (const auto parts = GearStacks::Pick(after, moved.changes.front().entry, 1); !parts.empty()) {
				RE::TESObjectREFR::RemoveItemData data{ Object(a_entry.base), 1 };
				data.stackData.push_back(parts.front().stack);
				a_ref->RemoveItem(data);
			}
			return false;
		}

		// Move's weapons and armor, by inner number: a take is of that very class, a stack at a time (the first one taken may move the
		// rest), what is worn last. With a_to the pieces go there, as they are.
		std::int64_t MoveGear(RE::TESObjectREFR* a_ref, std::uint32_t a_number, std::int64_t a_count, bool a_exact, RE::TESObjectREFR* a_to = nullptr)
		{
			const auto known = Gear().Find(a_number);
			const auto entry = known ? *known : GearStacks::Entry{};  // (a copy: reading stacks may name more)
			const auto object = Object(entry.base);
			if (!a_ref || !object || a_count == 0) {
				return 0;
			}
			SessionChanges(a_ref->GetFormID());
			if (a_to) {
				SessionChanges(a_to->GetFormID());
			}
			Guard        guard;
			std::int64_t done = 0;
			while (done < a_count && MakeGear(a_ref, a_number, entry, a_exact)) {
				++done;
			}
			while (done > a_count) {
				const auto stacks = Gifts::AllStacks(a_ref->GetFormID(), entry.base);
				const auto parts = stacks ? GearStacks::Pick(*stacks, entry, 1) : std::vector<GearStacks::Part>{};
				if (parts.empty()) {
					break;
				}
				const auto n = static_cast<std::int32_t>((std::min<std::int64_t>)(done - a_count, (*stacks)[parts.front().stack].count));
				const auto before = CountIn(a_ref, object);
				RE::TESObjectREFR::RemoveItemData data{ object, n };
				data.stackData.push_back(parts.front().stack);
				data.otherContainer = a_to;
				a_ref->RemoveItem(data);
				const auto gone = before - CountIn(a_ref, object);
				if (gone <= 0) {
					break;
				}
				done -= gone;
			}
			return done;
		}

		// Adds to (a_count > 0) or takes out of (< 0) an inventory OwnGear let us change, as one of Storage's own changes
		// (WorldSync doesn't report it); what was changed (a take takes no more than there is).
		// a_exact: a weapon or armor our game would make otherwise isn't put in.
		std::int64_t Move(RE::TESObjectREFR* a_ref, std::uint32_t a_item, std::int64_t a_count, bool a_exact = false)
		{
			if (Protocol::IsGearNumber(a_item)) {
				return MoveGear(a_ref, a_item, a_count, a_exact);
			}
			const auto object = Object(a_item);
			if (!a_ref || !object || a_count == 0) {
				return 0;
			}
			SessionChanges(a_ref->GetFormID());
			Guard guard;
			if (a_count > 0) {
				const auto n = static_cast<std::int32_t>((std::min<std::int64_t>)(a_count, Protocol::MAX_ITEM_COUNT));
				a_ref->AddObjectToContainer(object, nullptr, n, nullptr, RE::ITEM_REMOVE_REASON::kNone);
				return n;
			}
			const auto n = static_cast<std::int32_t>((std::min)(-a_count, CountIn(a_ref, object)));
			if (n <= 0) {
				return 0;
			}
			RE::TESObjectREFR::RemoveItemData data{ object, n };
			a_ref->RemoveItem(data);
			return -n;
		}

		// Whether workshop mode or the crafting menu open reads a_container: the workbench, or one the host's supply lines link
		// to it that we view with it.
		bool ReadByBench(std::uint32_t a_container)
		{
			return bench.menu != BenchMenu::kNone && a_container != 0 && (a_container == bench.id || std::ranges::contains(bench.supply, a_container));
		}

		// The containers whose copies changed since the last frame, for the open container menu to draw again (Frame). Every
		// one, not the last: a catch-up fills the workbench and the containers its supply lines link to in the same frame.
		std::vector<std::uint32_t> copiesChanged;

		// Our copy of a container (never our player: OwnGear refuses).
		std::int64_t ChangeCopy(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count, bool a_exact)
		{
			const auto ref = Ref(a_container);
			if (!ref || !Equipment::MayChange(ref, OwnGear::Change::kContainer)) {
				++counts.refusedOwn;
				return 0;
			}
			const auto done = Move(ref, a_item, a_count, a_exact);
			if (done != 0 && ReadByBench(a_container)) {
				bench.refresh = true;
			}
			if (done != 0 && !std::ranges::contains(copiesChanged, a_container)) {
				copiesChanged.push_back(a_container);
			}
			return done;
		}

		// ... of our own stash there: whatever our game makes of a weapon of ours is put back.
		std::int64_t ChangeOwnCopy(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count) { return ChangeCopy(a_container, a_item, a_count, false); }

		// Whether our own stash at a container can be changed now: it is in memory. (No 3D is needed: the engine's AddInventoryItem makes
		// the inventory list itself, as at a workbench far away.)
		bool StashHere(std::uint32_t a_container)
		{
			const auto ref = Ref(a_container);
			return ref && Equipment::MayChange(ref, OwnGear::Change::kContainer);
		}

		// Our player's inventory: only ever for a PlayerChange, which only StorageView::Client makes (one of our own moves
		// put right).
		std::int64_t ChangePlayer(const StorageView::PlayerChange& a_change)
		{
			const auto player = Player();
			if (!player || !Equipment::MayChange(player, OwnGear::Change::kStorageUndo)) {
				++counts.refusedOwn;
				return 0;
			}
			return Move(player, a_change.Item(), a_change.Count());
		}

		std::string_view TextKey(StorageView::Notice a_notice)
		{
			switch (a_notice) {
			case StorageView::Notice::kClosed:
				return "storage.closed";
			case StorageView::Notice::kTakeRefused:
				return "storage.take_refused";
			case StorageView::Notice::kPutRefused:
				return "storage.put_refused";
			case StorageView::Notice::kShort:
				return "storage.short";
			case StorageView::Notice::kSettleCut:
				return "storage.settle_cut";
			case StorageView::Notice::kBuildShort:
				return "storage.build_short";
			case StorageView::Notice::kPileFull:
				return "storage.pile_full";
			case StorageView::Notice::kNoAccess:
				return "storage.no_access";
			default:
				return "storage.closed";
			}
		}

		void DrainLocal();
		void SettleStash();
		void StashShort(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_missing);
		void EndClosedBenchView();
		bool BenchShown();

		class GameEngine final :
			public StorageView::Engine
		{
		public:
			std::map<std::uint32_t, std::int64_t> SharedIn(std::uint32_t a_container) override { return WorldSync::SharedIn(a_container); }

			std::set<std::uint32_t> Aliased(std::uint32_t a_container) override { return WorldSync::AliasedIn(a_container); }

			std::optional<std::map<std::uint32_t, std::int64_t>> GearIn(std::uint32_t a_container) override { return WorldSync::GearIn(a_container); }

			bool CanMake(std::uint32_t a_item) override { return Storage::CanMake(a_item); }

			bool SharedItem(std::uint32_t a_container, std::uint32_t a_item) override { return WorldSync::Shares(a_container, a_item); }

			bool PaysFromStash(std::uint32_t a_container) override { return ReadByBench(a_container); }

			bool BuildsFrom(std::uint32_t a_container) override { return bench.menu == BenchMenu::kWorkshop && ReadByBench(a_container); }

			StorageView::TakeBack TakeBackBuild(std::uint32_t a_piece) override
			{
				switch (WorkshopSync::TakeBackBuild(a_piece)) {
				case WorkshopSync::BuildTakeBack::kDone:
					return StorageView::TakeBack::kDone;
				case WorkshopSync::BuildTakeBack::kLater:
					return StorageView::TakeBack::kLater;
				default:
					return StorageView::TakeBack::kNo;
				}
			}

			void BuildSettled(std::uint32_t a_piece) override { WorkshopSync::BuildSettled(a_piece); }

			std::int64_t PutBack(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count) override
			{
				// Into our copy as one of Storage's own changes (the watcher leaves those out), then told as the put it is.
				const auto done = a_count > 0 ? ChangeOwnCopy(a_container, a_item, a_count) : 0;
				if (done > 0) {
					WorldSync::ReportBenchMove(a_container, a_item, static_cast<std::int32_t>(done));
				}
				return (std::max<std::int64_t>)(done, 0);
			}

			std::int64_t TakeOut(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count) override
			{
				// Out of our copy the same way, then told as the take it is.
				const auto done = a_count > 0 ? -ChangeOwnCopy(a_container, a_item, -a_count) : 0;
				if (done > 0) {
					WorldSync::ReportBenchMove(a_container, a_item, -static_cast<std::int32_t>(done));
				}
				return (std::max<std::int64_t>)(done, 0);
			}

			std::int64_t ChangeCopy(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count) override
			{
				return Storage::ChangeCopy(a_container, a_item, a_count, true);
			}

			std::int64_t ChangePlayer(const StorageView::PlayerChange& a_change) override { return Storage::ChangePlayer(a_change); }
			bool PlayerHere() override { return Storage::PlayerHere(); }

			void FlushLoot() override
			{
				WorldSync::FlushLoot();
				DrainLocal();  // our scripts' changes at a viewed workbench go to what was set aside, before what the view does next
				SettleStash();  // and what waited for a container is in it before a view sets its things aside
			}

			// (Every game of this version has its half: the server alone says whether there is a pile.)
			bool Pools() override { return true; }

			bool Related() override { return devRelated.value_or(StashWorld::Related(OwnOrigin(), hostOrigin)); }

			bool Used(std::uint32_t a_container) override { return UsedByPlayer(a_container); }

			std::int64_t MirroredIn(std::uint32_t a_container, std::uint32_t a_item) override { return mirrored.Of({ a_container, a_item }); }

			void Unput(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count, bool a_ours) override { mirrored.Unput({ a_container, a_item }, a_count, a_ours); }

			bool Named(std::uint32_t a_item) override
			{
				if (!Protocol::IsGearNumber(a_item)) {
					return Session::NamesForm(a_item);
				}
				const auto entry = Gear().Find(a_item);
				return entry && Session::NamesForm(entry->base) && std::ranges::all_of(entry->mods, [](const auto& a_mod) { return Session::NamesForm(a_mod.mod); });
			}

			std::int64_t ChangeStash(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count) override
			{
				return stashLater.Change(a_container, a_item, a_count, StashHere(a_container), ChangeOwnCopy, StashShort);
			}

			bool Reported(const Protocol::ContainerChange& a_change) override { return WorldSync::Loot().Unreport(a_change); }

			void Send(std::vector<std::uint8_t> a_packet) override { WorldSync::QueueEvent(std::move(a_packet)); }

			void Notify(StorageView::Notice a_notice) override
			{
				const bool atBench = (a_notice == StorageView::Notice::kClosed || a_notice == StorageView::Notice::kNoAccess) && bench.menu != BenchMenu::kNone;
				if (atBench && BenchShown()) {
					return;  // a supply line's workbench's view closed, not the workbench's: it is tried again quietly (OpenSupply)
				}
				Hud::Notify(Text::Get(atBench ? "storage.bench_closed" : TextKey(a_notice)));
			}

			void HideMenu() override
			{
				// Workshop mode and a crafting menu are never closed for it (only the workshop's own exit ends workshop mode:
				// MenuMessages.h): the view ends instead, and they read our copy's own things again.
				if (bench.menu != BenchMenu::kNone) {
					MainThread::Post([] { EndClosedBenchView(); });
					return;
				}
				// Not before the UI may be written to: the menu then stays open on our own copy, and closes as the player closes it.
				const auto queue = RE::UIMessageQueue::GetSingleton();
				if (queue && Hud::IsSettled() && OpenMenus::Open(OpenMenus::Menu::kContainer)) {
					queue->AddMessage(RE::ContainerMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide);
				}
			}

			Clock::time_point Now() override { return Clock::now(); }
		};

		GameEngine          engine;
		StorageView::Client client{ engine };  // main thread
		StorageView::Side&  side = client.State();
		std::atomic<bool>   ruleOn{ false };  // for the menu's entry points, which run on any thread
		std::atomic<bool>   gearOn{ false };  // weapons and armor in the pile, our half of it (ApplyGear)
		std::atomic<bool>   gearOpen{ false };
		StorageGate::GearHalf gearRule;  // what the session's rules ask of our half
		std::map<std::uint32_t, Protocol::StorageAccessRight> rights;  // what the session said of who may use a container (OnAccess)
		bool                hosting = false;
		std::optional<std::uint32_t> menuOn;  // the container our menu is open on (main thread)
		std::uint32_t                openedLast = 0;  // ... and was open on last, with its name then: the menu's page of who may use it
		std::string                  openedName;
		std::uint64_t       live = 0;  // the session we are welcomed into (0: none)
		Clock::time_point   scannedAt{};
		std::unordered_map<std::uint32_t, Clock::time_point> notStorage;  // the host's scan: since when
		std::unordered_map<std::uint32_t, Clock::time_point> relistTried;  // listed before, not listable from afar: since when
		StorageView::LostLooks lostLooks;  // the host's kept workbenches seen not to be our player's (ReleaseLost), main thread
		Clock::time_point      lostAt{};   // the last such look

		QuickLooks::Looks          looks;
		std::atomic<std::uint32_t> lookedAt{ 0 };  // client.Looking(), for the cell watch's thread

		// A save's record, read before the game says it has loaded (OnGameLoaded).
		StorageRecord::Record loaded;
		GearRecord::Record    loadedGear;  // of the save that loads, by our numbers of now (JoinGear)

		// ---- the host's workbench ----

		// The workbenches our own world's supply lines reach from a_ref's settlement, as the engine's gather finds them: its
		// own AddOtherContainers, called past our hook, the player left out.
		std::vector<std::uint32_t> SupplyOf(RE::TESObjectREFR* a_ref)
		{
			static REL::Relocation<AddOthersFn> addOthers{ ADD_OTHER_CONTAINERS };
			std::vector<std::uint32_t>          out;
			const auto                          at = SettlementOf(a_ref);
			if (!at) {
				return out;
			}
			ContainerList found;
			addOthers(found, at, true);
			for (const auto& container : found) {
				if (container && container.get() != a_ref) {
					out.push_back(container->GetFormID());
				}
			}
			return out;
		}

		// Workshop::AddOtherContainers, as the engine's gathers call it: for the settlement of the host's workbench we view, the
		// workbenches the host's supply lines link to it come first, in the host's order, then our own world's others, then
		// (unless the caller left it out) our player, as the engine's last (SupplyLines::Gathered). Anywhere else, the
		// engine's own.
		void GatherHook(ContainerList& a_list, RE::BGSLocation* a_location, bool a_noPlayer)
		{
			std::vector<std::uint32_t> keepers;
			{
				std::scoped_lock l{ gatherLock };
				if (a_location && a_location == gatherAt) {
					keepers = gatherSupply;
				}
			}
			if (keepers.empty()) {
				originalAddOthers(a_list, a_location, a_noPlayer);
				return;
			}
			std::vector<std::uint32_t> have;
			for (const auto& container : a_list) {
				have.push_back(container ? container->GetFormID() : 0);
			}
			const auto before = a_list.size();
			originalAddOthers(a_list, a_location, true);
			std::vector<RE::NiPointer<RE::TESObjectREFR>> added;
			std::vector<std::uint32_t>                    own;
			for (auto i = before; i < a_list.size(); ++i) {
				added.push_back(a_list[i]);
				own.push_back(a_list[i] ? a_list[i]->GetFormID() : 0);
			}
			a_list.erase(a_list.begin() + before, a_list.end());
			for (const auto id : SupplyLines::Gathered(have, own, keepers)) {
				const auto it = std::ranges::find_if(added, [&](const RE::NiPointer<RE::TESObjectREFR>& a_ref) { return a_ref && a_ref->GetFormID() == id; });
				RE::NiPointer<RE::TESObjectREFR> ref{ it != added.end() ? it->get() : Ref(id) };
				if (ref) {
					a_list.push_back(ref);
				}
			}
			if (!a_noPlayer) {
				if (const auto player = RE::PlayerCharacter::GetSingleton()) {
					a_list.push_back(RE::NiPointer<RE::TESObjectREFR>{ player });
				}
			}
			++gathered;
		}

		// Both of the engine's calls to Workshop::AddOtherContainers go through GatherHook: workshop mode's list and a
		// build's takes (Workshop::CollectLinkedWorkshopContainers), and the crafting menus' gather. One 14-byte stub serves
		// both (the trampoline keeps one per destination).
		void InstallGather()
		{
			auto& trampoline = REL::GetTrampoline();
			if (trampoline.free_size() < CALL_STUB) {
				REX::WARN("Storage: no room for the supply lines' hook ({} bytes free); a friend's builds at the host's settlements use our own world's supply lines", trampoline.free_size());
				return;
			}
			const std::array<std::pair<std::uintptr_t, const char*>, 2> sites{ { { HookChain::Site(COLLECT_LINKED.id(), COLLECT_LINKED_CALL, ADD_OTHER_CONTAINERS.address()), "workshop mode" },
				{ HookChain::Site(CRAFTING_GATHER.id(), CRAFTING_GATHER_CALL, ADD_OTHER_CONTAINERS.address()), "the crafting menus" } } };
			// The two calls share the hook and so one original (HookChain::Pick). It is the game's AddOtherContainers while either
			// still calls it, or another plugin's hook of it when that plugin has both (ours then goes in front of it and calls it).
			std::array<HookChain::Found, 2> found{};
			for (std::size_t i = 0; i < sites.size(); ++i) {
				found[i] = HookChain::AtCall(sites[i].first, ADD_OTHER_CONTAINERS.address());
			}
			const auto pick = HookChain::Pick(found, ADD_OTHER_CONTAINERS.address());
			if (pick) {
				originalAddOthers = reinterpret_cast<AddOthersFn>(*pick);  // set before the first patch, so the hook never finds none
			}
			for (std::size_t i = 0; i < sites.size(); ++i) {
				const auto& [site, what] = sites[i];
				if (!HookChain::Joins(found[i], pick)) {
					REX::WARN("Storage: {}' gather doesn't call Workshop::AddOtherContainers where 1.11.240 does (another plugin's patch?); a friend's builds there use our own "
							  "world's supply lines",
						what);
					continue;
				}
				HookChain::Note(found[i], std::format("Storage: {}' gather", what));
				trampoline.write_call<5>(site, &GatherHook);
				REX::INFO("Storage: {}' gather hooked ({:X}): at the host's workbench it finds the workbenches the host's supply lines link", what, site);
			}
		}

		void DrainLocal()
		{
			std::vector<LocalMove> moves;
			{
				std::scoped_lock l{ localLock };
				moves.swap(localInbox);
			}
			for (const auto& move : moves) {
				client.Local(move.container, move.item, move.count);  // nothing unless our copy of it shows the true copy
			}
		}

		void DrainUsed()
		{
			std::vector<PlayerUse> used;
			{
				std::scoped_lock l{ localLock };
				used.swap(usedInbox);
			}
			for (const auto& use : used) {
				client.PlayerUsed(use.item, use.count);
			}
		}

		// What waited for a container to load goes in or out, now that it is here. Not while its copy shows a friend's.
		void SettleStash()
		{
			if (!stashLater.Empty()) {
				stashLater.Settle([](std::uint32_t a_container) { return !side.Views(a_container) && StashHere(a_container); }, ChangeOwnCopy, StashShort);
			}
		}

		void StashShort(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_missing)
		{
			client.StashShort(a_container, a_item, a_missing);
			REX::INFO("Storage: our own things at {:08X} were to go into the shared pile, but {} of {:08X} aren't there: they come off our share", a_container, a_missing, a_item);
		}

		// The host's world and ours, told to each other (StashWorld::Related), again as our character gets its name or another save loads.
		void TellOrigin()
		{
			if (playedAs.empty()) {
				return;  // no character known yet: it would only say so (Session looks once a second)
			}
			if (auto origin = OwnOrigin(); toldOrigin != origin) {
				WorldSync::QueueEvent(Protocol::Encode(origin));
				toldOrigin = std::move(origin);
			}
		}

		// The engine's container of what workshop mode may build with, filled again from the workbench and the rest
		// (nothing outside workshop mode: it has no such container then).
		void RefillWorkshop()
		{
			static REL::Relocation<void (*)()> refill{ REL::ID(2194977) };  // Workshop::RefillSharedWorkshopContainer (+385C50)
			refill();
		}

		// a_fn with the open crafting menu, looked up as MenuInput looks one up: on the main thread between frames, with the UI
		// settled, only a menu OpenMenus says is up, and the reference let go before it returns (OpenMenusTests: no menu is
		// held where the engine's deadlock could take its chance).
		template <class Fn>
		void WithCraftingMenu(Fn&& a_fn)
		{
			MainThread::Assert("Storage::WithCraftingMenu");
			const auto ui = RE::UI::GetSingleton();
			const auto it = std::ranges::find_if(CRAFTING_MENUS, [](OpenMenus::Menu a_menu) { return OpenMenus::Open(a_menu); });
			if (!ui || !Hud::IsSettled() || it == CRAFTING_MENUS.end()) {
				return;
			}
			const auto name = OpenMenus::NAMES[static_cast<std::size_t>(*it)];
			const auto menu = ui->GetMenu(RE::BSFixedString{ std::string{ name }.c_str() });
			if (const auto workbench = menu && menu->OnStack() ? RE::fallout_cast<RE::WorkbenchMenuBase*>(menu.get()) : nullptr) {
				a_fn(*workbench);
			}
		}

		// The settlement workbench an open crafting menu reads (among its gather's containers); 0: none (a station outside
		// a settlement, an inspection from the Pip-Boy).
		std::uint32_t CraftingBench()
		{
			std::uint32_t found = 0;
			WithCraftingMenu([&](RE::WorkbenchMenuBase& a_menu) {
				for (const auto& container : a_menu.sharedContainers) {
					if (container && WorkshopSync::IsWorkbenchAnchor(container.get())) {
						found = container->GetFormID();
						return;
					}
				}
			});
			return found;
		}

		// What the menu reading our workbench shows is gathered again from it (the engine's own gather, as after a build).
		void RefreshBenchMenu()
		{
			if (bench.menu == BenchMenu::kWorkshop) {
				RefillWorkshop();
			} else if (bench.menu == BenchMenu::kCrafting) {
				WithCraftingMenu([](RE::WorkbenchMenuBase& a_menu) { a_menu.UpdateOptimizedAutoBuildInv(); });
			}
		}

		// The views of the workbenches the host's supply lines link to the one we view (SupplyLines.h), once its own view is
		// open: those no longer linked end, and the new ones open a few at a time (SupplyLines::Views: the server sends only
		// so many views' contents). The ones shown, and what the engine's gather is to find for its settlement.
		void OpenSupply()
		{
			if (bench.id == 0 || !side.Shows(bench.id)) {
				return;
			}
			const auto linked = heard.With(bench.id, [](std::uint32_t a_id) { return Ref(a_id) && KeeperOf(a_id) == Keeper::kFriend; });
			auto       viewed = side.Viewed();
			std::erase(viewed, bench.id);
			const auto step = bench.supplyViews.Next(linked, viewed, Clock::now());
			bool       changed = false;
			for (const auto link : step.close) {
				client.CloseOne(link);
				changed = true;
			}
			if (step.open && client.OpenAlso(*step.open)) {
				changed = true;
			}
			std::vector<std::uint32_t> supply;
			for (const auto link : step.wanted) {
				if (side.Shows(link)) {
					supply.push_back(link);
				}
			}
			if (supply != bench.supply) {
				if (supply.size() > bench.supply.size() && supply.size() == step.wanted.size()) {
					REX::INFO("Storage: the host's supply lines link {} workbench{} to {:08X}{}: our builds there use them too", supply.size(), supply.size() == 1 ? "" : "es",
						bench.id, linked.size() > step.wanted.size() ? std::format(" (of {}; the rest stay our own)", linked.size()) : "");
				}
				bench.supply = std::move(supply);
				SetGather(SettlementOf(Ref(bench.id)), bench.supply);
				changed = true;
			}
			if (changed) {
				bench.refresh = true;
			}
		}

		// Our view of the host's workbench our menu reads shows its true copy.
		bool BenchShown()
		{
			return bench.id != 0 && side.Shows(bench.id);
		}

		// A view of the workbench our menu reads, when a friend's game keeps it and our moves are settled.
		void OpenBench()
		{
			const auto now = Clock::now();
			if (side.Views(bench.id)) {
				OpenSupply();
				return;
			}
			if (!side.Shared() || bench.id == 0 || side.Viewing() || now < bench.retryAt || KeeperOf(bench.id) != Keeper::kFriend) {
				return;
			}
			if (side.Settling()) {
				return;  // the server refuses the view until our moves are settled: tried again then, and that wait is no failure
			}
			// A try: the next waits BENCH_RETRY, doubled each time one fails, up to BENCH_RETRY_MAX (reset as its contents come).
			bench.retryAt = now + bench.backoff;
			bench.backoff = (std::min<Clock::duration>)(bench.backoff * 2, BENCH_RETRY_MAX);
			client.Open(bench.id, true);
			if (side.Views(bench.id)) {
				REX::INFO("Storage: viewing the host's workbench {:08X} ({}): its junk, ammo and aid are the one pile", bench.id,
					bench.menu == BenchMenu::kWorkshop ? "workshop mode" : "a crafting menu");
			}
		}

		void CloseBench()
		{
			if (bench.id != 0 && side.Views(bench.id)) {
				client.MenuClosed();  // its supply lines' workbenches' views too
			}
			bench = {};
			SetGather(nullptr, {});
		}

		// The server closed our view of the host's workbench (its keeper away, or their world reloaded): the view ends at once,
		// so workshop mode and the menu read our copy's own things again; it opens again later (OpenBench). One of a workbench
		// its supply lines link to ends alone, and is tried again later (OpenSupply).
		void EndClosedBenchView()
		{
			if (bench.id != 0 && side.Views(bench.id) && !side.Shows(bench.id)) {
				client.MenuClosed();
				bench.supply.clear();
				SetGather(nullptr, {});
				bench.refresh = true;
				return;
			}
			for (const auto link : side.Viewed()) {
				if (link != bench.id && !side.Shows(link)) {
					client.CloseOne(link);
					bench.supplyViews.Closed(link, Clock::now());  // tried again after its backoff (OpenSupply)
					bench.refresh = true;
				}
			}
		}

		// Every frame: a crafting menu's workbench found, a view opened that couldn't be yet, and the menu filled again.
		void BenchFrame()
		{
			if (bench.menu == BenchMenu::kCrafting && bench.id == 0 && Clock::now() - bench.openedAt < CRAFTING_LOOK_FOR) {
				bench.id = CraftingBench();
			}
			if (bench.menu != BenchMenu::kNone) {
				DrainLocal();
				OpenBench();
			}
			if (const auto changed = std::exchange(bench.hostChanged, {});
				bench.menu != BenchMenu::kNone && SupplyLines::HostListChanged(bench.id, changed, [] { return SupplyOf(Ref(bench.id)); })) {
				bench.refresh = true;
			}
			if (std::exchange(bench.refresh, false)) {
				RefreshBenchMenu();
			}
		}

		// A settlement's workbench the host's game lists: only one of a settlement the host owns (a workbench whose
		// settlement is a friend's in their save, not the host's, stays theirs). WorkshopScript.SetOwnedByPlayer(true), the
		// way a settlement becomes the player's, makes the player's NPC the workbench's owner (SetActorOwner), and losing it
		// clears that (SetActorOwner(none)). On a save from normal play the workbenches' owner matched the script's own
		// OwnedByPlayer on all 23 (the rig, 2026-11-04). PlayerFaction counts too, as for the other storage the player owns.
		bool OwnBench(RE::TESObjectREFR* a_ref)
		{
			const auto owner = a_ref ? a_ref->GetOwner() : nullptr;
			return owner && (owner->GetFormID() == 0x00000007 || owner->GetFormID() == 0x0001C21C);  // the player's NPC, PlayerFaction
		}

		// The inventory of a container nobody opened yet, as the engine makes it on the first look (FirstLook.h; the call is the one
		// +4F6BB0 makes, as for a frame in Spawns). It marks nothing as changed, so nothing of it goes into a save.
		void MakeInventory(std::uint32_t a_id)
		{
			const auto ref = Ref(a_id);
			const auto base = ref && !ref->inventoryList ? ref->GetObjectReference() : nullptr;
			const auto container = base ? base->As<RE::TESObjectCONT>() : nullptr;
			if (!container) {
				return;
			}
			std::vector<FirstLook::Entry> entries;
			container->ForEachContainerObject([&](RE::ContainerObject& a_entry) {
				if (a_entry.obj) {
					const bool rolled = a_entry.obj->Is(RE::ENUM_FORM_ID::kLVLI) || a_entry.obj->Is(RE::ENUM_FORM_ID::kWEAP) || a_entry.obj->Is(RE::ENUM_FORM_ID::kARMO);
					entries.push_back(rolled ? FirstLook::Entry::kRolled : FirstLook::Entry::kPlain);
				}
				return true;
			});
			if (FirstLook::Makes(ref->inventoryList != nullptr, entries)) {
				ref->CreateInventoryList(container);
				++counts.firstLooks;
			}
		}

		// Our listing of a container, the workbench among them (SharedBench says it is storage while it is made). Our player's
		// moves and the engine's changes our game reports go out first: the listing holds them already (our world has them),
		// and the server counts none of ours numbered before it on top (StorageBook::List), so one sent after would count twice.
		std::optional<Protocol::StorageListing> Listing(std::uint32_t a_id)
		{
			WorldSync::FlushLoot();
			if (!WorldSync::Loot().Numbers().Numbers().Asking()) {  // else there is no listing now
				MakeInventory(a_id);
			}
			listingNow = a_id;
			auto listing = WorldSync::StorageListing(a_id);
			listingNow = 0;
			StorageGuard::Look(a_id, false);
			if (listing && !side.SendsListing(a_id, WorldSync::MovedSince(a_id))) {
				return std::nullopt;
			}
			return listing;
		}

		// Whether the scan lists a container: storage, not a vendor's, and a workbench only of a settlement the host owns.
		bool Listable(std::uint32_t a_id, const LootScope::HolderFacts& a_facts)
		{
			return a_facts.storage && !a_facts.vendorChest && (!a_facts.workshop || OwnBench(Ref(a_id)));
		}

		void MarkListed(std::uint32_t a_id)
		{
			side.MarkListed(a_id);
			NoteBench(a_id);
		}

		// The host's game: which of its kept workbenches its supply lines link to each it keeps, told to the session when that
		// changes (SupplyLines::Reporter). A linked workbench of a settlement it owns that isn't listed yet is listed first
		// (from afar: a workbench is a persistent reference); one of a settlement it doesn't own isn't linked (its own
		// stash, the host's game builds with it, but it isn't the session's).
		void ReportSupply()
		{
			const auto now = Clock::now();
			if (!hosting || !side.Rule() || now - linksAt < LINKS_INTERVAL || !WorldSync::InWorld()) {
				return;
			}
			linksAt = now;
			std::vector<std::uint32_t> kept;
			{
				std::scoped_lock l{ benchesLock };
				kept.assign(benches.begin(), benches.end());
			}
			std::ranges::sort(kept);
			int listed = 0;
			for (const auto id : kept) {
				const auto ref = Ref(id);
				if (!ref || KeeperOf(id) != Keeper::kUs) {
					continue;
				}
				std::vector<std::uint32_t> links;
				for (const auto link : SupplyOf(ref)) {
					const auto linkRef = Ref(link);
					if (!Protocol::IsShareableRef(link) || !linkRef || !WorkshopSync::IsWorkbenchAnchor(linkRef) || !OwnBench(linkRef)) {
						continue;
					}
					if (!side.Listed(link)) {
						if (listed >= LIST_PER_SCAN) {
							continue;  // the next look
						}
						const auto listing = Listable(link, WorldSync::HolderFactsOf(link)) ? Listing(link) : std::nullopt;
						if (!listing) {
							continue;
						}
						WorldSync::QueueEvent(Protocol::Encode(*listing, Protocol::MessageType::kReportStorage));
						MarkListed(link);
						++listed;
					}
					links.push_back(link);
				}
				if (auto report = reporter.Update(id, std::move(links))) {
					REX::INFO("Storage: our supply lines link {} workbench{} to {:08X}: a friend building there uses them too", report->links.size(),
						report->links.size() == 1 ? "" : "es", id);
					WorldSync::QueueEvent(Protocol::Encode(*report, Protocol::MessageType::kReportBenchLinks));
				}
			}
		}

		// A workbench is nobody's shared pile any more: nothing of it is kept here, so it is listed afresh (and its supply
		// lines told afresh) if it is ever our storage again.
		void ForgetBench(std::uint32_t a_id)
		{
			side.Release(a_id);
			{
				std::scoped_lock l{ benchesLock };
				benches.erase(a_id);
			}
			reporter.Forget(a_id);
			notStorage.erase(a_id);
			relistTried.erase(a_id);
		}

		// The host's game: a workbench it keeps whose settlement its player owns no longer (lost, or handed over: the
		// workshop's script clears the workbench's owner, OwnBench) is given back to the session (Protocol::StorageRelease),
		// so its pile stops being the shared one now and not when our world next loads. Our game keeps it until the server's
		// word that nobody does (OnOwners), so the moves numbered before that still land in it. Two looks in a row must find
		// it so (StorageView::LostLooks): the owner is read from afar, and in the moments around a load.
		void ReleaseLost()
		{
			const auto now = Clock::now();
			if (!hosting || !side.Rule() || now - lostAt < LOST_INTERVAL || !WorldSync::InWorld()) {
				return;
			}
			lostAt = now;
			auto kept = side.Known();
			{
				std::scoped_lock l{ benchesLock };
				kept.insert(kept.end(), benches.begin(), benches.end());
			}
			std::vector<std::uint32_t> unowned;
			for (const auto id : kept) {
				const auto ref = Ref(id);
				if (ref && WorkshopSync::IsWorkbenchAnchor(ref) && side.KeepsBench(id) && !OwnBench(ref)) {
					unowned.push_back(id);
				}
			}
			for (const auto id : lostLooks.Look(std::move(unowned))) {
				switch (KeeperOf(id)) {
				case Keeper::kUs:
					WorldSync::FlushLoot();  // our moves at it so far go first: they were made at the shared pile
					WorldSync::QueueEvent(Protocol::Encode(Protocol::StorageRelease{ id }));
					++counts.released;
					REX::INFO("Storage: {:08X} is no longer a settlement of ours: its pile is given back (each player's own again once the server says so)", id);
					break;
				case Keeper::kNone:
					ForgetBench(id);  // listed, and the session never kept it (its table was full): ours alone again
					break;
				default:
					break;
				}
			}
		}

		// Why a container that friends are shut out of isn't listed: said once for each in a run of the game, after UNLISTED_SAID_AT
		// looks in a row (the first ones fail while the session's answer or its inventory is on the way).
		constexpr int UNLISTED_SAID_AT = 10;

		std::map<std::uint32_t, int> unlisted;  // looks in a row that gave no listing

		void NotListed(std::uint32_t a_id)
		{
			if (unlisted.size() >= 256 && !unlisted.contains(a_id)) {
				return;
			}
			if (++unlisted[a_id] != UNLISTED_SAID_AT) {
				return;
			}
			const auto all = Gifts::AllStacks(a_id, 0);  // 0: of every base
			const auto own = Gifts::OwnStacks(a_id);
			REX::WARN("Storage: {:08X} could not be listed {} times in a row, so friends can't use it: session asked={} inventory={} weapons and armor={}", a_id, UNLISTED_SAID_AT,
				WorldSync::Loot().Numbers().Numbers().Asking() ? "no answer yet" : "answered", all ? "read" : "not read",
				!GearOn()                       ? "not shared" :
				!own                            ? "can't be told from copies of gifts" :
				!Gear().Count(*own).has_value() ? "one has no number" :
				                                  "counted");
		}

		void Scan()
		{
			const auto now = Clock::now();
			if (!hosting || !side.Rule() || now - scannedAt < SCAN_INTERVAL || !WorldSync::InWorld()) {
				return;
			}
			scannedAt = now;
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto tes = RE::TES::GetSingleton();
			if (!player || !tes) {
				return;
			}
			std::erase_if(notStorage, [&](const auto& a_entry) { return now - a_entry.second >= NOT_STORAGE_FOR; });
			std::vector<std::uint32_t> found;
			tes->ForEachReferenceInRange(player->data.location, SCAN_RADIUS, [&](RE::TESObjectREFR* a_ref) {
				const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
				if (!base || !base->Is(RE::ENUM_FORM_ID::kCONT)) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				const auto id = a_ref->GetFormID();
				if (Protocol::IsShareableRef(id) && !side.Listed(id) && !notStorage.contains(id)) {
					found.push_back(id);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			int listed = 0;
			for (const auto id : found) {
				if (listed >= LIST_PER_SCAN) {
					break;
				}
				const auto facts = WorldSync::HolderFactsOf(id);
				if (!Listable(id, facts)) {
					notStorage[id] = now;
					continue;
				}
				const auto listing = Listing(id);
				if (!listing) {
					++counts.listFailed;  // the ledger is still asking, or the engine has the container's contents to roll yet: next time
					NotListed(id);
					continue;
				}
				WorldSync::QueueEvent(Protocol::Encode(*listing, Protocol::MessageType::kReportStorage));
				MarkListed(id);
				unlisted.erase(id);
				++listed;
			}
			// What was listed before and the server holds stale now (our world loaded, or we rejoined) is listed again wherever it
			// is, so friends at a settlement we are not standing in are not shut out of its chests until we walk back. One our game
			// doesn't hold in memory (or whose inventory isn't made) stays stale until we come near, tried again after a while
			// (apart from notStorage: the radius pass lists it as soon as we are near). None while the ledger still asks: nothing
			// can be listed until its catch-up has come, and that is no reason to wait.
			std::erase_if(relistTried, [&](const auto& a_entry) { return now - a_entry.second >= NOT_STORAGE_FOR; });
			const bool asking = WorldSync::Loot().Numbers().Numbers().Asking();
			for (const auto id : asking ? std::vector<std::uint32_t>{} : side.ToRelist()) {
				if (listed >= LIST_PER_SCAN) {
					break;
				}
				if (notStorage.contains(id) || relistTried.contains(id) || std::ranges::find(found, id) != found.end()) {
					continue;
				}
				const auto facts = Ref(id) ? WorldSync::HolderFactsOf(id) : LootScope::HolderFacts{};
				const auto listing = Listable(id, facts) ? Listing(id) : std::nullopt;
				if (!listing) {
					relistTried[id] = now;
					if (Ref(id)) {  // else it is only far away
						NotListed(id);
					}
					continue;
				}
				WorldSync::QueueEvent(Protocol::Encode(*listing, Protocol::MessageType::kReportStorage));
				MarkListed(id);
				unlisted.erase(id);
				++listed;
			}
		}

		std::uint32_t ParseHex(std::string_view a_text)
		{
			std::uint32_t value = 0;
			std::from_chars(a_text.data(), a_text.data() + a_text.size(), value, 16);
			return value;
		}

		// Our half of weapons and armor in the pile goes as the rules say (gearRule). On while a container's or a workbench's menu is open
		// it waits for the menu to close (Frame): what that shows was read without them.
		void ApplyGear()
		{
			if (gearRule.on && !gearOn && (menuOn || bench.menu != BenchMenu::kNone)) {
				return;
			}
			gearOpen = gearRule.open;
			if (gearOn.exchange(gearRule.on) == gearRule.on) {
				return;
			}
			StorageGuard::SetGear(gearRule.on);
			if (gearRule.on && hosting) {
				side.UnlistAll();        // each container is told again, with them
				StorageGuard::OnLoad();  // and is looked at now, for what an NPC takes before that
			}
			REX::INFO("Storage: weapons and armor are {} shared storage{}", gearRule.on ? "in" : "out of", gearRule.on && !gearRule.open ? ", only until friends have theirs back" : "");
		}

		std::string_view Name(Keeper a_keeper)
		{
			switch (a_keeper) {
			case Keeper::kUs:
				return "ours";
			case Keeper::kFriend:
				return "a friend's";
			default:
				return "not shared storage";
			}
		}
	}

	namespace
	{
		// The quick list at a container another game keeps: viewed as its menu's would be while the list shows it (QuickLooks.h).
		void LookFrame()
		{
			static const Perf::Part part = Perf::Named("Storage looks");  // what it costs with no list up: `perf Storage looks`
			const Perf::Scope       timed{ part };
			std::uint32_t shown = 0;
			if (side.Shared() && !menuOn && bench.menu == BenchMenu::kNone && !OpenMenus::Open(OpenMenus::Menu::kContainer)) {
				shown = QuickList::Container();
				const auto ref = shown != 0 ? Ref(shown) : nullptr;
				if (!ref || !side.MayLook(shown, WorkshopSync::IsWorkbenchAnchor(ref), [](std::uint32_t a_id) { return WorldSync::Loot().Ours(a_id); })) {
					shown = 0;
				}
			}
			const auto now = Clock::now();
			if (client.TakeLookRefused()) {
				looks.NotNow(now);
			}
			switch (looks.Step(now, shown, client.Looking())) {
			case QuickLooks::Act::kOpen:
				if (!client.LookAt(shown)) {
					looks.NotNow(now);
				}
				break;
			case QuickLooks::Act::kClose:
				DrainLocal();
				client.LookEnds();
				break;
			case QuickLooks::Act::kNone:
				break;
			}
			lookedAt = client.Looking().value_or(0);
		}

		// The cell of the container a look views is about to detach (kPreDetach), before it can unload: our player can travel while
		// the list is up, and the frame that would close the view comes after the loading screen.
		class CellSink :
			public RE::BSTEventSink<RE::CellAttachDetachEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::CellAttachDetachEvent& a_event, RE::BSTEventSource<RE::CellAttachDetachEvent>*) override
			{
				if (lookedAt.load() != 0 && a_event.cell && a_event.type == RE::CellAttachDetachEvent::EVENT_TYPE::kPreDetach) {
					if (MainThread::IsMain()) {
						const auto ref = Ref(lookedAt.load());
						if (ref && ref->parentCell == a_event.cell) {
							Travelling();
						}
					} else {
						++offThread;
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			std::atomic<std::uint32_t> offThread{ 0 };
		};
		CellSink cellSink;
	}

	void Travelling()
	{
		if (client.Looking()) {
			DrainLocal();
			client.LookEnds();
			lookedAt = 0;
		}
	}

	void OnWelcome(const Protocol::SessionRules& a_rules, bool a_hosting, std::uint64_t a_session)
	{
		const bool a_rule = a_rules.KeepsStorage(), a_shared = a_rules.sharedStorage;
		rights.clear();  // told again after this
		openedLast = 0;
		hosting = a_hosting;
		live = a_session;
		mirrored.Play(a_session);
		hostOrigin.reset();
		toldOrigin.reset();
		client.SetOurs([](std::uint32_t a_id) { return WorldSync::Loot().Ours(a_id); });
		client.OnWelcome(a_rule, a_hosting, a_session);
		client.SetShared(a_shared, std::nullopt, false);
		StorageGuard::SetSharing(a_shared);
		StorageGuard::ForgetKept();  // the owner table comes again
		ruleOn = a_rule;
		hostingOn = a_rule && a_hosting;
		ForgetBenches();  // the owner table comes again
		heard.Clear();    // so do the supply lines
		reporter.Forget();
		linksAt = {};
		bench.supply.clear();
		bench.supplyViews.Clear();
		SetGather(nullptr, {});
		bench.retryAt = {};
		bench.backoff = BENCH_RETRY;
		notStorage.clear();
		relistTried.clear();
		scannedAt = {};
		lostLooks.Clear();
		lostAt = Clock::now();  // the first look a while after the owner table has come
		gearRule = StorageGate::GearHalf::Of(a_rules, a_hosting);
		ApplyGear();
		REX::INFO("Storage: shared storage {}{} ({} of our moves at a friend's storage still to be answered)", a_shared ? "on" : a_rule ? "off, kept for when it is on again" : "off",
			a_rule && a_hosting ? " (our game keeps the true copies)" : "", side.InFlight());
	}

	bool OnRuleChanged(const Protocol::SessionRules& a_rules)
	{
		const bool a_kept = a_rules.KeepsStorage(), a_shared = a_rules.sharedStorage;
		if (live == 0) {
			return false;
		}
		const bool was = side.Shared();
		if (a_kept != ruleOn) {
			const auto session = live;
			const auto host = hosting;
			REX::INFO("Storage: the session {} keeping storage as it runs: our side as at a rejoin", a_kept ? "starts" : "stops");
			auto origins = std::pair{ std::move(hostOrigin), std::move(toldOrigin) };  // the server doesn't say them again
			OnDisconnected();
			OnWelcome(a_rules, host, session);
			std::tie(hostOrigin, toldOrigin) = std::move(origins);
		} else {
			client.SetShared(a_shared, menuOn, menuOn && KeeperOf(*menuOn) == Keeper::kFriend);
			StorageGuard::SetSharing(a_shared);
			if (!a_shared && bench.id != 0) {  // workshop mode or a crafting menu reads our own workbench again, and no other
				bench.supply.clear();
				SetGather(nullptr, {});
				bench.refresh = true;
			}
		}
		gearRule = StorageGate::GearHalf::Of(a_rules, hosting);
		ApplyGear();
		if (side.Shared() == was) {
			return false;
		}
		REX::INFO("Storage: the host turned shared storage {} as the session runs", a_shared ? "on" : "off");
		return true;
	}

	void OnDisconnected()
	{
		const auto unanswered = side.InFlight();
		client.OnDisconnected();  // nobody's truth now: the session's things leave our copy; what we sent unanswered stays on its way
		// Workshop mode or a crafting menu still open reads our own stash again now: no Frame() runs out of a session.
		if (std::exchange(bench.refresh, false)) {
			RefreshBenchMenu();
		}
		StorageGuard::SetSharing(false);
		StorageGuard::ForgetKept();
		ruleOn = false;
		hostingOn = false;
		ForgetBenches();
		heard.Clear();
		bench.supply.clear();
		bench.supplyViews.Clear();
		SetGather(nullptr, {});
		live = 0;
		lostLooks.Clear();
		if (unanswered != 0) {
			REX::INFO("Storage: {} of our moves at a friend's storage had no answer as the connection went: kept, and settled when we rejoin (sent late if the session never numbered them)", unanswered);
		}
	}

	void OnOwners(const Protocol::StorageOwners& a_owners)
	{
		client.OnOwners(a_owners, menuOn, [](std::uint32_t a_id) { return WorldSync::Loot().Ours(a_id); });
		for (const auto& owner : a_owners.entries) {
			StorageGuard::SetKept(owner.container, owner.ownerId != 0);
			if (hosting && owner.ownerId != 0) {
				StorageGuard::Look(owner.container, false);  // an NPC may take from it before it is listed
			}
			if (owner.ownerId == 0) {
				// Given back (the host's player owns its settlement no longer): nobody's shared pile, each player's own again.
				ForgetBench(owner.container);
				if (owner.container == bench.id) {
					bench.refresh = true;  // workshop mode or a crafting menu there reads our own stash again
				}
				REX::INFO("Storage: {:08X} is nobody's shared pile any more (the host's game gave it back): each player's own again", owner.container);
				continue;
			}
			NoteBench(owner.container);  // a workbench kept: its changes are watched (WatchesBench)
		}
		bench.retryAt = {};  // a workbench our menu reads may be kept now: its view opens (BenchFrame)
		bench.supplyViews.Clear();  // a linked workbench may be kept now: tried at once
	}

	void OnBenchLinks(const Protocol::BenchLinks& a_links)
	{
		heard.Take(a_links);  // views open or end with the next frame (OpenSupply)
	}

	void OnMarks(const Protocol::PileMarks& a_marks)
	{
		client.OnMarks(a_marks);
	}

	void OnTotals(const Protocol::PileTotals& a_totals)
	{
		const auto& numbers = WorldSync::Loot().Numbers().Numbers();
		for (const auto& stack : client.OnTotals(a_totals, numbers.Next(), numbers.Waiting() != 0)) {
			REX::INFO("Storage: our containers have {} of {:08X} at {:08X} other than the session's count of the shared pile: to be put right", stack.count, stack.item, stack.container);
			WorldSync::CorrectStorage({ stack.container, stack.item, stack.count });
		}
	}

	void Corrected(const LootSync::Corrected& a_told)
	{
		using What = LootSync::Corrected::What;
		const auto& [container, item, count, builder] = a_told.change;
		if (a_told.what == What::kWaits) {
			REX::INFO("Storage: the correction of {} of {:08X} at {:08X} waits: the container {} ({} held now)", count, item, container,
				!a_told.reachable ? "isn't in our loaded world" : !a_told.stocked ? "has no inventory yet" : "isn't ready, or other changes wait for it first", a_told.before);
		} else if (a_told.what == What::kLeftOut) {
			REX::WARN("Storage: the correction of {} of {:08X} at {:08X} was left out: {} in our game ({} held)", count, item, container, LootScope::Name(a_told.scope), a_told.after);
		} else if (a_told.Whole()) {
			REX::INFO("Storage: the correction of {} of {:08X} at {:08X} went in: {} held before, {} now{}", count, item, container, a_told.before, a_told.after,
				a_told.stocked ? "" : " (it had no inventory before)");
		} else {
			REX::WARN("Storage: the correction of {} of {:08X} at {:08X} didn't go in whole: {} held before, {} now{}", count, item, container, a_told.before, a_told.after,
				a_told.stocked ? "" : " (it had no inventory before)");
		}
	}

	void OnStashRefused(const Protocol::StashRefusal& a_refusal)
	{
		client.OnStashRefused(a_refusal);
	}

	void OnAccess(const Protocol::StorageAccessRight& a_right)
	{
		StorageGuard::OnAccess(a_right);
		rights.insert_or_assign(a_right.container, a_right);
		REX::INFO("Storage: {:08X} {}", a_right.container, a_right.owner ? "is ours to share" : a_right.mayUse ? "is ours to use too" : "isn't ours to use");
	}

	void OnGoodbye(const Protocol::Goodbye& a_goodbye)
	{
		client.OnGoodbye(a_goodbye);
		REX::INFO("Storage: the session let us go: {}", a_goodbye.all ? "our share of the shared containers is back in our own" : "not all of our share could be handed out; the rest waits in the session");
	}

	void OnWorldOrigin(const Protocol::WorldOrigin& a_origin)
	{
		if (hosting) {
			return;
		}
		hostOrigin = a_origin;
		if (StashWorld::Related(OwnOrigin(), hostOrigin)) {
			REX::INFO("Storage: our world and the host's may be made from the same save: our own things stay out of the shared pile, both have them already");
		}
	}

	bool Leave()
	{
		return client.Leave();
	}

	bool MayGo()
	{
		return client.Left() != StorageView::Client::Leaving::kWaiting;
	}

	bool PileChange(const Protocol::IndexedContainerChange& a_change)
	{
		return client.PileChange(a_change);
	}

	bool PileBack(std::uint32_t a_index)
	{
		return client.PileBack(a_index);
	}

	bool OwnShare(std::uint32_t a_index)
	{
		return client.OwnShare(a_index);
	}

	bool PlayerHere()
	{
		const auto player = Player();
		return player && WorldSync::InWorld() && Equipment::MayChange(player, OwnGear::Change::kStorageUndo);  // (what ChangePlayer asks)
	}

	void Rewound(std::uint32_t a_next)
	{
		client.Rewound(a_next);
	}

	void CopyMoved(const Protocol::ContainerChange& a_change, bool a_ours)
	{
		mirrored.Moved({ a_change.container, a_change.item }, a_change.count, a_ours);
	}

	std::int64_t PutThere(std::uint32_t a_container, std::uint32_t a_item)
	{
		return mirrored.Now({ a_container, a_item });
	}

	bool UsedByPlayer(std::uint32_t a_container)
	{
		return untouched.Used(a_container, InventoryChanged(Ref(a_container)));
	}

	void SessionChanges(std::uint32_t a_container)
	{
		if (const auto ref = Ref(a_container)) {
			untouched.SessionChanges(a_container, InventoryChanged(ref));
		}
	}

	void PlayerMoved(std::uint32_t a_container)
	{
		if (!side.Views(a_container)) {  // else it was a move in the host's things, and ours are set aside
			untouched.PlayerMoved(a_container);
		}
	}

	void PlayedAs(std::uint32_t a_character)
	{
		StashWorld::PlayedAs(playedAs, a_character);
	}

	std::vector<std::uint8_t> SaveWorldRecord()
	{
		StashWorld::Record record{ playedAs, untouched.All(), stashLater.Waiting(), mirrored.All(), mirrored.Session() };
		GearRecord::Record gear;  // (SaveGear's)
		GearRecord::Split(record, gear);
		return record.Empty() ? std::vector<std::uint8_t>{} : StashWorld::Encode(record);
	}

	void LoadWorldRecord(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve)
	{
		auto record = StashWorld::Decode(a_bytes, a_resolve, a_version);
		if (!record) {
			REX::WARN("Storage: ignoring an unreadable record of our own things at shared containers");
			return;
		}
		playedAs = std::move(record->characters);
		untouched.Set(std::move(record->untouched));
		stashLater.Set(std::move(record->waiting));
		mirrored.Set(std::move(record->mirrored), record->mirroredSession);
	}

	void OnEarlier(const Protocol::StorageListing& a_earlier)
	{
		for (const auto& stack : a_earlier.stacks) {
			mirrored.AtLeast({ a_earlier.container, stack.item }, stack.count);
		}
	}

	void OnContents(const Protocol::StorageListing& a_contents)
	{
		if (a_contents.container == bench.id && side.Shows(bench.id)) {
			bench.backoff = BENCH_RETRY;
		}
		if (bench.id != 0 && a_contents.container != bench.id && side.Shows(a_contents.container)) {
			bench.supplyViews.Shown(a_contents.container);
		}
		client.OnContents(a_contents);
	}

	void OnRefused(const Protocol::StorageRefusal& a_refusal)
	{
		client.OnRefused(a_refusal);
	}

	void OnCaughtUp(const Protocol::StorageCaughtUp& a_caughtUp)
	{
		const auto& loot = WorldSync::Loot();
		const auto  settles = side.Stats().settles;
		const auto  lateBefore = side.Stats().late;
		client.OnCaughtUp(a_caughtUp.asked, loot.Asked(), loot.Numbers().Numbers().Next(), loot.Numbers().Numbers().Waiting() != 0);
		if (side.Stats().settles != settles) {
			REX::INFO("Storage: caught up (request {}): settled our moves at a friend's storage ({} our world lacks, {} still unnumbered sent late)", a_caughtUp.asked,
				side.Lacks(), side.Stats().late - lateBefore);
		}
	}

	void BeforeSaveOrLoad()
	{
		DrainLocal();
		client.BeforeSaveOrLoad();
		// A save in workshop mode: its view opens again after it (BenchFrame), and the engine's container is filled again.
		bench.retryAt = {};
		bench.refresh = true;
	}

	void OnGameLoaded()
	{
		StorageGuard::OnLoad();
		openedLast = 0;
		// Connected, our world is the session's from here (a save from another adopts it): the save's unanswered moves count
		// only when they were made in it. Alone, they wait for a welcome into the save's session.
		if (live != 0) {
			mirrored.Play(live);
		}
		auto       record = std::exchange(loaded, {});
		const auto point = WorldSync::Loot().Point();  // the session's changes the save's world has (its own record)
		const auto session = live != 0 ? live : record.session != 0 ? record.session : point.sessionId;
		const auto pile = std::move(record.pile);  // (of another session: what was on its way into its pile is our own again)
		const bool same = record.session == session;
		if (!same) {
			record = {};
		}
		client.OnLoad(session, record.unanswered, record.lacks, record.lacksFrom, point.sessionId == session ? point.containerFrom : 0, record.gaveBack, pile, same);
		client.LoadHands(std::exchange(loadedGear, {}).hands);
		bench = {};  // a load ends workshop mode and the menus
		SetGather(nullptr, {});
		reporter.Forget();  // our world's supply lines may differ
		linksAt = {};
		{
			std::scoped_lock l{ localLock };
			localInbox.clear();
			usedInbox.clear();
		}
		notStorage.clear();
		relistTried.clear();
		lostLooks.Clear();  // a workbench's owner is read afresh, a while after the load
		lostAt = Clock::now();
		if (!record.unanswered.empty() || !record.lacks.empty()) {
			REX::INFO("Storage: the save was made with {} of our moves at a friend's storage unanswered, and its world lacking {} of them numbered; they are settled once the catch-up has come",
				record.unanswered.size(), record.lacks.size());
		}
	}

	void IdleFrame()
	{
		SettleStash();
		client.HandsFrame();
	}

	void Frame()
	{
		buildsFromBench.store(!hosting && bench.menu == BenchMenu::kWorkshop && bench.id != 0 && side.Shows(bench.id));
		DrainUsed();
		ApplyGear();
		TellOrigin();
		SettleStash();
		client.Frame();
		if (client.DoneDue()) {
			client.TellDone(WorldSync::StorageDone());
		}
		// The true copy's contents came into our copy (or a friend's change did) while our container menu shows it: the menu drew its
		// lists before, so they are drawn again, or a take names a stack of the copy the menu no longer holds.
		const auto changed = std::exchange(copiesChanged, {});
		if (StorageView::RedrawDue(menuOn, menuOn && std::ranges::contains(changed, *menuOn) ? *menuOn : 0)) {
			Equipment::RedrawContainerMenu();
		}
		// A catch-up that left the ledger waiting settles once the wait is over (a gap given up on asks for nothing more).
		const auto& loot = WorldSync::Loot();
		if (client.RetryCaughtUp(loot.Asked(), loot.Numbers().Numbers().Next(), loot.Numbers().Numbers().Waiting() != 0)) {
			REX::INFO("Storage: settled our moves at a friend's storage once the changes we waited for were given up on ({} our world lacks)", side.Lacks());
		}
		Scan();
		ReleaseLost();
		ReportSupply();
		BenchFrame();
		LookFrame();
	}

	SavedRecord SaveRecord()
	{
		auto               record = StorageRecord::Of(side, client.Stash());
		GearRecord::Record gear;  // (SaveGear's)
		GearRecord::Split(record, gear);
		return record.Empty() ? SavedRecord{} : SavedRecord{ StorageRecord::VersionFor(record), StorageRecord::Encode(record) };
	}

	void LoadRecord(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes, const SavedIds::ToOurs& a_toOurs)
	{
		loaded = {};
		if (auto record = StorageRecord::Decode(a_version, a_bytes)) {
			if (const auto gone = StorageRecord::ToOurs(*record, a_toOurs); gone != 0) {
				REX::INFO("Storage: {} entries of the save's record name a mod that is gone; left out", gone);
			}
			loaded = std::move(*record);
		} else {
			REX::WARN("Storage: ignoring an unreadable record of our unanswered moves");
		}
	}

	std::vector<std::uint8_t> SaveGear()
	{
		GearRecord::Record record;
		auto               storage = StorageRecord::Of(side, client.Stash());
		GearRecord::Split(storage, record);
		StashWorld::Record world{ .characters = {}, .untouched = {}, .waiting = stashLater.Waiting(), .mirrored = mirrored.All(), .mirroredSession = mirrored.Session() };
		GearRecord::Split(world, record);
		record.lootSession = WorldSync::Loot().Point().sessionId;
		if (record.lootSession != 0) {
			(void)GearRecord::Split(WorldSync::Loot().Waiting(), &record);
		}
		record.hands = client.Hands();
		return GearRecord::Encode(record, Gear());
	}

	void LoadGear(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes, const SavedIds::ToOurs& a_toOurs)
	{
		loadedGear = {};
		auto read = GearRecord::Decode(a_version, a_bytes, a_toOurs, Gear());
		if (!read) {
			REX::WARN("Storage: ignoring an unreadable record of the weapons and armor in shared storage ({} bytes)", a_bytes.size());
			return;
		}
		if (read->gone != 0) {
			REX::INFO("Storage: {} entries of the save's weapons and armor in shared storage name a mod that is gone, or there is no number for them; left out", read->gone);
		}
		loadedGear = std::move(read->record);
	}

	void JoinGear()
	{
		if (loadedGear.Empty()) {
			return;
		}
		REX::INFO("Storage: the save's weapons and armor in shared storage: {} moves unanswered, {} on their way in, {} counted, {} changes and {} of our own wait, {} owed to or by our player",
			loadedGear.unanswered.size(), loadedGear.onWay.size(), loadedGear.balances.size(), loadedGear.waiting.size(), loadedGear.later.size(), loadedGear.hands.size());
		GearRecord::Join(loadedGear, loaded);
		GearRecord::Join(loadedGear, stashLater, mirrored);
		WorldSync::AddWaiting(loadedGear.lootSession, loadedGear.waiting);
	}

	void RevertRecord()
	{
		loaded = {};
		loadedGear = {};
		playedAs.clear();
		untouched.Set({});
		stashLater.Set({});
		mirrored.Set({}, 0);
	}

	void Unsent(std::span<const std::uint8_t> a_packet)
	{
		if (Protocol::PeekType(a_packet) != Protocol::MessageType::kReportContainer) {
			return;
		}
		if (const auto change = Protocol::DecodeContainerChange(a_packet); change && !Protocol::IsBuiltHolder(*change)) {  // (a built one's: WorldSync::Unsent)
			++counts.unsentSeen;
			client.Unsent(*change);
		}
	}

	GearWire::Wire& Gear()
	{
		static GearWire::Wire wire;
		return wire;
	}

	namespace
	{
		void SayNoNumber(std::uint32_t a_container, std::string_view a_what)
		{
			static std::set<std::uint32_t> logged;
			++counts.gearUnsaid;
			if (logged.size() < 256 && logged.insert(a_container).second) {
				REX::WARN("Storage: {:08X} has a weapon or armor there is no number for ({} kinds came up in this run of the game); not sent: its {}", a_container, Gear().Size(), a_what);
			}
		}
	}

	bool GearOn() { return gearOn; }

	bool GearOpen() { return gearOpen; }

	void GearUnknown(std::uint32_t a_container)
	{
		if (hosting) {
			side.Unlist(a_container);
		} else {
			client.CopyShort(a_container);
		}
	}

	void ShowGear(const Protocol::ContainerChange& a_change) { client.ShowGear(a_change, gearOpen); }

	std::int64_t GearShown(std::uint32_t a_container, std::uint32_t a_item) { return client.Showing(a_container, a_item); }

	namespace
	{
		// A friend's change is in a container of ours (a_done of it): the bench menus our player may have open.
		void HostChanged(const Protocol::ContainerChange& a_change, std::int64_t a_done)
		{
			if (ReadByBench(a_change.container)) {
				bench.refresh = true;
			} else if (hosting && a_done != 0 && bench.menu != BenchMenu::kNone && bench.id != 0 && !std::ranges::contains(bench.hostChanged, a_change.container)) {
				bench.hostChanged.push_back(a_change.container);  // one our supply lines link to the workbench we're at? (BenchFrame)
			}
			if (tracing) {
				REX::INFO("Storage: trace a friend's change at {:08X}: {} of {:08X} (made {})", a_change.container, a_change.count, a_change.item, a_done);
			}
		}
	}

	bool KeepsPile() { return side.Host(); }

	void TooManyKinds(std::uint32_t a_container)
	{
		static std::set<std::uint32_t> logged;
		++counts.gearTooFull;
		if (logged.size() < 256 && logged.insert(a_container).second) {
			REX::WARN("Storage: {:08X} holds more than {} kinds of things, weapons or armor among them: not listed, the session keeps what it was last told of it", a_container, Protocol::MAX_STORAGE_STACKS);
		}
		if (!std::exchange(tooFullSaid, true)) {
			Hud::Notify(Text::Get("storage.too_full"));
		}
	}

	bool CanMake(std::uint32_t a_item)
	{
		const auto entry = Gear().Find(a_item);
		return entry && !gearOdd.contains(a_item) && Drops::CanPlace(GearStacks::ItemOf(*entry));
	}

	std::optional<std::int64_t> GearHere(std::uint32_t a_container, std::uint32_t a_item)
	{
		const auto entry = Gear().Find(a_item);
		return entry ? Gifts::OwnCount(a_container, *entry) : std::nullopt;
	}

	std::int64_t PutGear(const Protocol::ContainerChange& a_change)
	{
		MainThread::Assert("Storage::PutGear");
		const auto done = ChangeCopy(a_change.container, a_change.item, a_change.count, true);
		StorageGuard::Look(a_change.container, true);
		HostChanged(a_change, done);
		return done;
	}

	std::int64_t TakeGear(const Protocol::ContainerChange& a_change, bool a_toPlayer)
	{
		MainThread::Assert("Storage::TakeGear");
		const auto ref = Ref(a_change.container);
		const auto player = a_toPlayer ? Player() : nullptr;
		if (!ref || !Equipment::MayChange(ref, OwnGear::Change::kContainer) || (a_toPlayer && (!player || !Equipment::MayChange(player, OwnGear::Change::kStorageUndo)))) {
			++counts.refusedOwn;
			return 0;
		}
		const auto done = MoveGear(ref, a_change.item, a_change.count, true, player);
		StorageGuard::Look(a_change.container, true);
		if (done != 0 && !std::ranges::contains(copiesChanged, a_change.container)) {
			copiesChanged.push_back(a_change.container);
		}
		HostChanged(a_change, done);
		return -done;
	}

	void GearUncounted(std::uint32_t a_container)
	{
		SayNoNumber(a_container, "listing: the session keeps what it was last told of it");
	}

	void GearUnsent(std::span<const std::uint8_t> a_packet)
	{
		std::uint32_t container = 0;
		std::string   what = "message";
		if (const auto listing = Protocol::DecodeStorageListing(a_packet); listing && Protocol::PeekType(a_packet) == Protocol::MessageType::kReportStorage) {
			container = listing->container;
			what = "listing: the session keeps what it was last told of it";
		} else if (const auto move = Protocol::DecodeContainerChange(a_packet); move && Protocol::PeekType(a_packet) == Protocol::MessageType::kReportContainer) {
			container = move->container;
			what = "move";
		} else if (const auto took = Protocol::DecodeOthersTook(a_packet); took && Protocol::PeekType(a_packet) == Protocol::MessageType::kReportOthersTook) {
			container = took->container;
			what = "NPC's take: no friend's share is paid for it";
		} else if (const auto stash = Protocol::DecodeStashReport(a_packet); stash && Protocol::PeekType(a_packet) == Protocol::MessageType::kReportStash) {
			container = stash->container;
			what = "player's own things: they stay theirs";
			client.OnStashRefused({ .container = stash->container, .reason = Protocol::StashReason::kCantHold, .stacks = stash->stacks });
		}
		SayNoNumber(container, what);
	}

	void OnMenuShown(RE::ObjectRefHandle a_container)
	{
		// The container our menu is open on is remembered with the rule off too: it may come on (or the owners arrive) with the menu open.
		MainThread::Post([a_container] {
			if (const auto ref = a_container.get()) {
				const auto id = ref->GetFormID();
				menuOn = id;
				openedLast = id;
				const char* name = ref->GetDisplayFullName();
				openedName = name ? name : "";
				if (ruleOn) {
					client.Open(id, KeeperOf(id) == Keeper::kFriend);
				}
			}
		});
	}

	std::optional<StorageAccessPage::Page> AccessPage()
	{
		if (openedLast == 0 || live == 0) {
			return std::nullopt;
		}
		const auto right = rights.find(openedLast);
		const auto ref = Ref(openedLast);
		return StorageAccessPage::Of({ .container = openedLast,
			.name = openedName,
			.shared = side.Shared(),
			.hosting = hosting,
			.workbench = ref && WorkshopSync::IsWorkbenchAnchor(ref),
			.keeper = KeeperOf(openedLast),
			.right = right != rights.end() ? &right->second : nullptr });
	}

	bool SetAccess(const Protocol::SetStorageAccess& a_set)
	{
		if (live == 0) {
			return false;
		}
		engine.Send(Protocol::Encode(a_set));
		return true;
	}

	void OnMenuClosed()
	{
		MainThread::Post([] {
			menuOn.reset();
			if (ruleOn) {  // nothing more to do without the rule (a friend's storage is never viewed)
				client.MenuClosed();
			}
		});
	}

	namespace
	{
		class WorkshopModeWatcher final :
			public RE::BSTEventSink<RE::Workshop::WorkshopModeEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::Workshop::WorkshopModeEvent& a_event, RE::BSTEventSource<RE::Workshop::WorkshopModeEvent>*) override
			{
				OnWorkshopMode(a_event.workshop ? a_event.workshop->GetFormID() : 0, a_event.start);
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		WorkshopModeWatcher workshopModeWatcher;

		// The game's Papyrus AddItem and RemoveItem, run as delay functors on the main thread (GameScript's AddItemFunctor and
		// RemoveItemFunctor; their operator(), vtable slot 1, returns a BSScript::Variable through a hidden pointer).
		using RunFn = void* (*)(void*, void*);
		RunFn originalAddRun = nullptr;
		RunFn originalRemoveRun = nullptr;

		void* AddRun(void* a_this, void* a_result)
		{
			++scripted;
			const auto result = originalAddRun(a_this, a_result);
			--scripted;
			return result;
		}

		void* RemoveRun(void* a_this, void* a_result)
		{
			++scripted;
			const auto result = originalRemoveRun(a_this, a_result);
			--scripted;
			return result;
		}

		bool HookRun(std::uintptr_t a_vtable, REL::ID a_run, RunFn a_hook, RunFn& a_original, std::string_view a_name)
		{
			const auto slot = a_vtable + sizeof(void*);
			const auto current = *reinterpret_cast<const std::uintptr_t*>(slot);
			// The game's Run, or another plugin's hook of the slot (ours then calls it).
			if (!HookChain::Note(HookChain::AtSlot(current, a_run.address()), std::format("Storage: the scripts' {}", a_name))) {
				REX::WARN("Storage: the scripts' {} isn't where 1.11.240 has it (another plugin's patch?): a script's {} at the host's workbench counts as a move of ours", a_name,
					a_name);
				return false;
			}
			a_original = reinterpret_cast<RunFn>(current);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(a_hook));
			return true;
		}
	}

	void Install()
	{
		static bool installed = false;
		if (std::exchange(installed, true)) {
			return;
		}
		RE::Workshop::RegisterForWorkshopModeEvent(&workshopModeWatcher);
		RE::CellAttachDetachEventSource::CellAttachDetachEventSourceSingleton::GetSingleton().source.RegisterSink(&cellSink);
		const bool add = HookRun(RE::VTABLE::GameScript____AddItemFunctor[0].address(), REL::ID(2253314), &AddRun, originalAddRun, "AddItem");
		const bool remove = HookRun(RE::VTABLE::GameScript____RemoveItemFunctor[0].address(), REL::ID(2253317), &RemoveRun, originalRemoveRun, "RemoveItem");
		REX::INFO("Storage: watching workshop mode; the scripts' AddItem {} and RemoveItem {}", add ? "watched" : "not watched", remove ? "watched" : "not watched");
		InstallGather();
		StorageGuard::Install();
	}

	void OnWorkshopMode(std::uint32_t a_workshop, bool a_start)
	{
		MainThread::Post([a_workshop, a_start] {
			if (!a_start) {
				if (bench.menu == BenchMenu::kWorkshop) {
					CloseBench();
				}
				return;
			}
			CloseBench();
			// The settlement's workbench is its workshop reference itself, a container (Workshop::GetWorkshopContainer takes the
			// workshop when its base is a CONT, as every settlement's is).
			const auto ref = Ref(a_workshop);
			const auto base = ref ? ref->GetObjectReference() : nullptr;
			bench.menu = BenchMenu::kWorkshop;
			bench.id = base && base->Is(RE::ENUM_FORM_ID::kCONT) && WorkshopSync::IsWorkbenchAnchor(ref) ? a_workshop : 0;
			bench.openedAt = Clock::now();
			OpenBench();
		});
	}

	void OnWorkbenchMenu(bool a_opening)
	{
		MainThread::Post([a_opening] {
			if (!a_opening) {
				if (bench.menu == BenchMenu::kCrafting) {
					CloseBench();
				}
				return;
			}
			if (bench.menu == BenchMenu::kWorkshop) {
				return;  // a menu over workshop mode reads the same workbench
			}
			CloseBench();
			bench.menu = BenchMenu::kCrafting;
			bench.openedAt = Clock::now();
			bench.id = CraftingBench();  // or found in the next frames (BenchFrame)
			OpenBench();
		});
	}

	bool SharedBench(std::uint32_t a_container)
	{
		return side.KeepsBench(a_container, listingNow == a_container);
	}

	bool WatchesBench(std::uint32_t a_container)
	{
		if (!ruleOn) {
			return false;
		}
		std::scoped_lock l{ benchesLock };
		return benches.contains(a_container);
	}

	bool KeepsTrueCopies()
	{
		return hostingOn;
	}

	bool Scripted()
	{
		return scripted > 0;
	}

	void LocalChange(std::uint32_t a_container, std::uint32_t a_item, std::int32_t a_count)
	{
		std::scoped_lock l{ localLock };
		if (localInbox.size() < MAX_LOCAL) {
			localInbox.push_back({ a_container, a_item, a_count });
		}
	}

	void PlayerUsed(std::uint32_t a_item, std::int32_t a_count)
	{
		if (!buildsFromBench.load() || a_item == 0 || a_count <= 0) {
			return;
		}
		std::scoped_lock l{ localLock };
		if (usedInbox.size() < MAX_LOCAL) {
			usedInbox.push_back({ a_item, a_count });
		}
	}

	bool BuildPlaced(std::uint32_t a_piece, std::uint32_t a_bench)
	{
		MainThread::Assert("Storage::BuildPlaced");
		DrainUsed();
		return client.BuildPlaced(a_piece, a_bench);
	}

	void OwnScrap()
	{
		MainThread::Assert("Storage::OwnScrap");
		client.OwnScrap();
	}

	std::int64_t UndoOnPlayer(const StorageView::PlayerChange& a_change)
	{
		MainThread::Assert("Storage::UndoOnPlayer");
		return ChangePlayer(a_change);
	}

	bool ApplyAtBench(const Protocol::ContainerChange& a_change)
	{
		if (!WatchesBench(a_change.container)) {
			return false;
		}
		HostChanged(a_change, Move(Ref(a_change.container), a_change.item, a_change.count));
		return true;
	}

	void BenchChanged(std::uint32_t a_container)
	{
		if (ReadByBench(a_container)) {
			bench.refresh = true;
		}
	}

	bool Tracing()
	{
		return tracing;
	}

	Keeper KeeperOf(std::uint32_t a_container)
	{
		return side.KeeperOf(a_container, [](std::uint32_t a_id) { return WorldSync::Loot().Ours(a_id); });
	}

	std::optional<std::uint32_t> ViewFrom(std::uint32_t a_container)
	{
		return side.ViewFrom(a_container);
	}

	std::uint32_t KeptSince(std::uint32_t a_container)
	{
		return side.KeptSince(a_container);
	}

	bool Aliased(std::uint32_t a_container, std::uint32_t a_item)
	{
		return side.Aliased(a_container, a_item);
	}

	bool Reporting(const Protocol::ContainerChange& a_change)
	{
		return client.Reporting(a_change);
	}

	std::int32_t OwnTaken(const Protocol::ContainerChange& a_change)
	{
		return client.OwnTaken(a_change);
	}

	void OwnStorage(const Protocol::IndexedContainerChange& a_change, bool a_lacking)
	{
		client.OwnStorage(a_change, a_lacking);
	}

	void CopyShort(std::uint32_t a_container)
	{
		client.CopyShort(a_container);
	}

	void OwnPut(std::uint32_t a_container)
	{
		side.OwnPut(a_container, Clock::now());
	}

	void OthersTook(std::uint32_t a_container)
	{
		side.Unlist(a_container);  // listed again by the next scan, as it is now
	}

	void Short(std::uint32_t a_index, const Protocol::ContainerChange& a_change, std::int32_t a_missing)
	{
		WorldSync::QueueEvent(Protocol::Encode(Protocol::StorageShort{ a_index, a_missing }));
		side.Unlist(a_change.container);  // listed again, as it is now
		side.NoteShort();
		REX::INFO("Storage: change {} took {} of {:08X} from {:08X}, but this world's copy of it holds {} fewer than that (a world loaded since, or an item this game doesn't share); "
				  "the taker's game is asked to give those back",
			a_index, -a_change.count, a_change.item, a_change.container, a_missing);
	}

	bool Applying()
	{
		return applying;
	}

	std::string Describe()
	{
		const auto& s = side.Stats();
		const auto& c = client.Stats();
		return std::format("storage={}{} owners={} viewing={}{} looks={} lookOffThread={} inFlight={} settling={} lacks={} setAside={} views={} shown={} refusedTakes={} refusedPuts={} shortTakes={} "
						   "unanswered={} unsent={} overflow={} lacking={} lacksDropped={} settles={} late={} settlingClosed={} corrected={} takenBack={} usedUp={} outAgain={} copyShorts={} "
						   "givenBack={} closedByHost={} unmatched={} listed={} shorts={} listPutOff={} firstLooks={} ownRefused={} bench={}:{:08X} benches={} localKept={} localUnpaid={} stashPaid={} "
						   "supply={} linkedHeard={} linkedSent={} linkReports={} supplyGathers={} released={} buildsFollowed={} buildsTakenBack={} buildsKept={} "
						   "buildsUnsettled={} stashIn={} stashBack={} stashAgain={} sharesBack={} owed={} stashLater={} untouched={} mirrored={} related={} gearKinds={} gearNamed={} gearTold={} gearUnnamed={} gearUnknown={} gearUnsent={} gearOdd={} gearTooFull={} handsWait={}/{}",
			side.Rule() ? "on" : "off", hosting ? "(host)" : "", side.OwnerCount(), side.Viewing() ? std::format("{:08X}", *side.Viewing()) : "-", client.Looking() ? "(quick list)" : "", c.looks, cellSink.offThread.load(), side.InFlight(),
			side.Settling() ? 1 : 0, side.Lacks(), c.setAside, s.views, c.shown, s.refusedTakes, s.refusedPuts, s.shortTakes, s.unanswered, s.unsent, s.overflow, s.lacking,
			s.lacksDropped, s.settles, s.late, s.settlingClosed, s.corrected, c.takenBack, c.usedUp, c.outAgain, c.copyShorts, c.givenBack, s.closedByHost, s.unmatched, s.listed, s.shorts, counts.listFailed, counts.firstLooks,
			counts.refusedOwn, bench.menu == BenchMenu::kWorkshop ? "workshop" : bench.menu == BenchMenu::kCrafting ? "crafting" : "none", bench.id,
			[] {
				std::scoped_lock l{ benchesLock };
				return benches.size();
			}(),
			c.localKept, c.localUnpaid, c.stashPaid, bench.supply.size(), heard.Benches(), reporter.Benches(), reporter.Reports(), gathered.load(), counts.released,
			c.buildsFollowed, c.buildsTakenBack, c.buildsKept, c.buildsUnsettled, c.stashIn, c.stashBack, c.stashAgain, c.sharesBack, c.owed, stashLater.Waiting().size(), untouched.All().size(), mirrored.All().size(),
			hosting ? "-" : engine.Related() ? "yes" : "no", Gear().Size(), Gear().Stats().named, Gear().Stats().told, Gear().Stats().unnamed, Gear().Stats().unknown,
			counts.gearUnsaid, counts.gearOdd, counts.gearTooFull, client.Hands().size(), c.handsWait);
	}

	std::string Command(std::string_view a_args)
	{
		std::vector<std::string_view> args;
		for (std::size_t at = 0; at < a_args.size();) {
			const auto end = a_args.find(' ', at);
			const auto word = a_args.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at);
			if (!word.empty()) {
				args.push_back(word);
			}
			if (end == std::string_view::npos) {
				break;
			}
			at = end + 1;
		}
		if (args.empty() || args[0] == "status") {
			return Describe();
		}
		if (args[0] == "owners") {
			return std::format("{} containers kept in the session", side.OwnerCount());
		}
		// Whether our world counts as made from the host's save: as told, or as a test needs it.
		if (args[0] == "related") {
			devRelated = args.size() < 2 || args[1] == "auto" ? std::nullopt : std::optional{ args[1] == "on" };
			return std::format("related={}", engine.Related() ? "yes" : "no");
		}
		if (args[0] == "gear") {
			return gearOn ? gearOpen ? "gear=on" : "gear=going home" : "gear=off";
		}
		// Who may use a container. The server decides, as for any player: what it says comes back as our right to it.
		if (args[0] == "rule" && args.size() > 1) {
			const auto id = ParseHex(args[1]);
			if (args.size() > 2) {
				const auto rule = StorageDev::ReadRule(id, std::span{ args }.subspan(2));
				if (!rule || !SetAccess(*rule)) {
					return "error: storage rule <ref> everyone | owner | chosen [+<player id>] [-<player id>], in a session";
				}
				return "asked";
			}
			const auto right = rights.find(id);
			return std::format("{:08X} {} keeper={} gear={}", id, StorageDev::Describe(right != rights.end() ? &right->second : nullptr), Name(KeeperOf(id)), gearOn ? "on" : "off");
		}
		if (args[0] == "close") {
			client.MenuClosed();
			return "closed";
		}
		// The workbench our workshop mode or crafting menu reads, and what each of the engine's lists holds of an item: our
		// copy of the workbench, workshop mode's own container (Workshop::RefillSharedWorkshopContainer's), and the open
		// crafting menu's (WorkbenchMenuBase::sharedContainerRef, its gather's).
		if (args[0] == "bench") {
			std::string out = std::format("bench={} {:08X} viewing={} shows={} keeper={}", bench.menu == BenchMenu::kWorkshop ? "workshop" : bench.menu == BenchMenu::kCrafting ? "crafting" : "none",
				bench.id, side.Viewing() == bench.id && bench.id != 0, bench.id != 0 && side.Shows(bench.id), Name(KeeperOf(bench.id)));
			for (const auto link : bench.supply) {
				out += std::format(" supply={:08X}:{}", link, side.Shows(link) ? "shown" : "closed");
			}
			if (hosting && bench.id != 0) {
				for (const auto link : SupplyOf(Ref(bench.id))) {
					out += std::format(" ourLine={:08X}", link);
				}
			}
			const auto object = args.size() > 1 ? Object(ParseHex(args[1])) : nullptr;
			if (!object) {
				return out;
			}
			static REL::Relocation<std::uint32_t*> sharedHandle{ REL::ID(4797256) };  // the workshop's shared container (+30F76EC)
			RE::ObjectRefHandle handle;
			std::memcpy(&handle, sharedHandle.get(), sizeof(handle));
			const auto workshopList = handle ? handle.get() : RE::NiPointer<RE::TESObjectREFR>{};
			std::int64_t craftingList = -1;
			WithCraftingMenu([&](RE::WorkbenchMenuBase& a_menu) { craftingList = CountIn(a_menu.sharedContainerRef.get(), object); });
			out += std::format(" item={:08X} copy={} workshopList={} craftingList={} player={}", object->GetFormID(), CountIn(Ref(bench.id), object),
				workshopList ? CountIn(workshopList.get(), object) : -1, craftingList, CountIn(Player(), object));
			for (const auto link : bench.supply) {
				out += std::format(" at{:08X}={}", link, CountIn(Ref(link), object));
			}
			return out;
		}
		// What a build does with each of its components, in workshop mode: Workshop::RemoveItemFromWorkshopContainers (the
		// workbench, then the supply lines' benches, then the player), then the build list is filled again, as
		// Workshop::PlaceCurrentReference does once the piece is placed (no piece is placed here).
		if (args[0] == "trace") {
			tracing = args.size() < 2 || args[1] != "off";
			return tracing ? "tracing the watched workbenches' changes (the plugin log)" : "trace off";
		}
		if (args[0] == "build") {
			if (!OpenMenus::Open(OpenMenus::Menu::kWorkshop) || args.size() < 3) {
				return "error: storage build <item> <count>, in workshop mode";
			}
			const auto object = Object(ParseHex(args[1]));
			std::uint32_t count = 0;
			std::from_chars(args[2].data(), args[2].data() + args[2].size(), count);
			if (!object || count == 0) {
				return "error: item or count";
			}
			using RemoveFn = void (*)(RE::TESBoundObject*, std::uint32_t);
			static REL::Relocation<RemoveFn> remove{ REL::ID(2195117) };  // (+392340)
			const auto before = CountIn(Ref(bench.id), object);
			const auto carried = CountIn(Player(), object);
			remove(object, count);
			RefillWorkshop();
			return std::format("built with {} of {:08X}: workbench {} -> {}, player {} -> {}", count, object->GetFormID(), before, CountIn(Ref(bench.id), object), carried,
				CountIn(Player(), object));
		}
		if (args.size() < 2) {
			return "error: storage [status | owners | keeper <ref> | view <ref> | close | bench [item] | build <item> <count> | count <ref> <item> | take <ref> <item> <count> | put <ref> <item> <count> | gear [on] | rule <ref> [everyone | owner | chosen [+id] [-id]]]";
		}
		const auto id = ParseHex(args[1]);
		const auto ref = Ref(id);
		if (!ref) {
			return std::format("error: no reference {:08X}", id);
		}
		if (args[0] == "keeper") {
			const auto owner = side.OwnerOf(id);
			const auto refOwner = ref->GetOwner();
			return std::format("{:08X}: {} (owner {}) storage={} viewFrom={} refOwner={:08X} ownBench={}", id, Name(KeeperOf(id)), owner ? std::to_string(*owner) : "none",
				WorldSync::HolderFactsOf(id).storage, side.ViewFrom(id) ? std::to_string(*side.ViewFrom(id)) : "-", refOwner ? refOwner->GetFormID() : 0, OwnBench(ref));
		}
		if (args[0] == "view") {
			client.Open(id, KeeperOf(id) == Keeper::kFriend);
			return side.Viewing() == id ? "viewing" : std::format("not viewed: {}", Name(KeeperOf(id)));
		}
		if (args.size() < 3) {
			return "error: missing item";
		}
		const auto item = ParseHex(args[2]);
		const auto object = Object(item);
		if (!object) {
			return std::format("error: no item {:08X}", item);
		}
		const auto player = Player();
		if (args[0] == "count") {
			return std::format("{:08X} holds {} of {:08X}; our player {}", id, CountIn(ref, object), item, CountIn(player, object));
		}
		std::int32_t count = 1;
		if (args.size() > 3) {
			std::from_chars(args[3].data(), args[3].data() + args[3].size(), count);
		}
		if (count <= 0 || !player) {
			return "error: count";
		}
		// A transfer between our player and the container, as the menu makes one (its event is WorldSync's to report).
		if (args[0] == "take") {
			RE::TESObjectREFR::RemoveItemData data{ object, (std::min)(count, static_cast<std::int32_t>(CountIn(ref, object))) };
			data.otherContainer = player;
			// What moved, read before the call: the engine writes the request's count back (it said 0 for every move).
			const auto moved = data.count;
			if (moved > 0) {
				ref->RemoveItem(data);
			}
			return std::format("took {}", moved);
		}
		if (args[0] == "put") {
			RE::TESObjectREFR::RemoveItemData data{ object, (std::min)(count, static_cast<std::int32_t>(CountIn(player, object))) };
			data.otherContainer = ref;
			const auto moved = data.count;
			if (moved > 0) {
				player->RemoveItem(data);
			}
			return std::format("put {}", moved);
		}
		return "error: unknown storage command";
	}
}
