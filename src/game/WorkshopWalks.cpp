#include "game/WorkshopShared.h"

// WorkshopSync's part for the cells as they attach: what the host scrapped and built there before the session, told once to the friends,
// and the workbenches seen.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// ---- Cells as they attach -----------------------------------------------------------------

		// A cell that left between two looks at a piece is noticed before the second, which is dropped then (Compare::Drop).
		static_assert(CELL_LOOK_INTERVAL <= BenchCompare::LOOK_AGAIN);

		std::set<std::uint32_t> attachedCells;  // the cells attached at the last look
		Clock::time_point       nextCellLook{};

		// The cells attached since the last look (after a game load, all of them), and (a_all) every cell attached now.
		std::vector<AttachedCell> NewlyAttachedCells(std::vector<WorkshopCells::Where>* a_all)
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
			return base && (base->GetFormID() >> 24) != 0xFF && !base->Is(RE::ENUM_FORM_ID::kMISC) && Buildable(base);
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
				.kind = &ClearableKind,
				.scrappable = &CanScrap,
				.scripted = [](RE::TESObjectREFR& a_ref) { return HasScripts(&a_ref); },
				.holdsItems = [](RE::TESObjectREFR& a_ref) { return HoldsItems(&a_ref); },
				.inArea = &InBenchArea };
		}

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
				if (piece.bench != 0 && piece.buildable && !piece.copy && !piece.off) {  // built in a settlement: no other wire is touched
					MendWire(*ref);
				}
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

		// ---- The workbenches seen ----

		std::uint32_t benchWorld = 0;  // the worldspace whose persistent cell was looked over for workbenches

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
	}
}
