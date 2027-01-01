#include "game/WorkshopShared.h"

#include "game/WorkshopSync.h"

// WorkshopSync's part for the settlement's own pieces in a friend's workshop mode: scrapped, stored and moved by asking the host.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
	namespace Parts
	{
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
	}
}
