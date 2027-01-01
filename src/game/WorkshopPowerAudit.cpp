#include "game/WorkshopParts.h"

#include "game/RefSet.h"
#include "game/SaveGuard.h"
#include "game/SharedWorkshop.h"
#include "game/WorkshopSync.h"
#include "Runtime.h"

// WorkshopSync's part for the power audit: what our workbenches' power grids name, and no grid of ours names a copy (see
// WorkshopPower). What it shares with the rest is in WorkshopParts.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// The game's own functions (REMOVE_GRID_ITEM, DISCONNECT_SPLINE in WorkshopParts.h) were found in 1.11.240, their names from
		// the game's symbols of an earlier version, where the same code sits 0x1000 lower.

		WorkshopPower::Counts    untied;              // copies found tied into our power, and what became of them
		std::uint32_t            wiresUntied = 0;     // wires of ours strung to a copy, removed with it
		std::uint32_t            audits = 0;
		std::uint32_t            stuckWarned = 0;
		RefSet                   retired;            // copies switched off and kept: the game kept them tied in
		RefSet                   keptTied;           // copies an audit could not take off: the session's audit tries them no more
		std::uint32_t            auditSkips = 0;     // ... skipped by it since
		std::uint64_t            frameNumber = 0;
		std::uint64_t            gridNamedFrame = ~0ull;
		std::unordered_set<std::uint32_t> gridNamed;  // what the benches' grids name, as of gridNamedFrame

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

		// The handle of the reference that has this ID now, 0 for none (RefSet).
		std::uint32_t HandleOf(std::uint32_t a_id)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			return ref ? ref->GetHandle().get_handle() : 0;
		}

		// The game, as WorkshopPower asks it about our copies.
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

		std::vector<WorkshopPower::Grid> AllGrids()
		{
			PowerEngine engine;
			return engine.Grids();
		}

		void TakeOffPower(std::uint32_t a_copy)
		{
			PowerEngine engine;
			WorkshopPower::Remove(engine, a_copy, untied);
		}
	}

	std::string AuditNow()
	{
		const auto before = untied;
		AuditPower("dev");
		return std::format("audit: found={} detached={} retired={}", untied.found - before.found, untied.detached - before.detached, untied.retired - before.retired);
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
}
