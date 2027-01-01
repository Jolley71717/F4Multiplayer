#include "game/WorkshopShared.h"

#include "game/WorkshopSync.h"

// WorkshopSync's part for a friend's workshop mode: what its keys do on the host's pieces, our pieces that become copies of
// the host's, and the wires taken off or kept.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
	namespace Parts
	{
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
		std::string ScrapParts(const RE::TESObjectREFR& a_ref, bool a_flag)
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

		// The workbench the engine itself holds as current: the static, unless one of our scopes has set it (then what it was before).
		std::uint32_t EngineBench()
		{
			static REL::Relocation<std::uint32_t*> current{ CURRENT_WORKSHOP };
			return benchScopes > 0 ? engineBench : *current;
		}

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
				DiscardCopy(it->second);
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
	}
}
