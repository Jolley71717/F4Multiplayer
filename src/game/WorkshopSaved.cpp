#include "game/WorkshopShared.h"

// WorkshopSync's part for what an earlier session left in a save: the copies its record names and the pieces buried under the ground,
// taken away as their cells load, and a piece of ours or a copy that already stands where a friend's piece goes.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
	namespace Parts
	{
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

		// A copy left in this save by an earlier session: the same object at the same spot (taken over, a deleted one would
		// be removed twice), and none of ours.
		RE::TESObjectREFR* FindExisting(const Protocol::WorkshopItem& a_item)
		{
			return AtSpot(a_item, [](RE::TESObjectREFR* a_ref) { return !IsWorkshopObject(a_ref); });
		}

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
}
