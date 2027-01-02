#include "game/WorkshopShared.h"

// WorkshopSync's part for the console: what it says of a piece, a workbench or the sharing, and the switches tests use.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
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
	std::string DescribePutAway()
	{
		MainThread::Assert("WorkshopSync::DescribePutAway");
		return DescribePutAwayState() + "; " + WorkshopCleared::Describe();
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
		std::map<std::string_view, std::size_t> byWhat;
		std::map<std::uint32_t, std::size_t>    scripted;  // by base: what could go but for a script on it
		std::string                             ids;
		std::size_t                             listed = 0;
		for (const auto& ref : around) {
			const std::string_view what = WorkshopCleared::WhatOf(ClearedWorkshop(), *a_bench, *ref);
			++byWhat[what];
			if (what == "scripted") {
				++scripted[ref->GetObjectReference()->GetFormID()];
			}
			if (what == "hidden" && listed < 40) {
				++listed;
				ids += std::format(" {:08X}", ref->GetFormID());
			}
		}
		std::string out = std::format("clearable: {} looked at", around.size());
		for (const auto& [what, count] : byWhat) {
			out += std::format(" {}={}", what, count);
		}
		if (!scripted.empty()) {
			out += " scriptedBases:";
			std::size_t named = 0;
			for (const auto& [base, count] : scripted) {
				if (++named > 40) {
					out += std::format(" and {} more", scripted.size() - 40);
					break;
				}
				out += std::format(" {:08X}x{}", base, count);
			}
		}
		return out + " |" + ids;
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
		       std::format(" builtBefore={} (queued={}) wiresDrawn={} movedOwn={} movedOwnAcross={} ownRefused={} ownLinked={} olderForgotten={} settledAgain={} putBack={} unshaped={} (told={} givenUp={})", builtWalk.Reported(), builtWalk.Queued(), wiresDrawn, counts.movedOwn, counts.movedOwnAcross, counts.ownRefused, counts.ownLinked, counts.olderForgotten, settledAgain, putBack, unshapedWires.Size(), unshapedTold, unshapedWires.GivenUp()) +
		       std::format(" scriptBuilt(found={} gone={} moved={} known={} rounds={} unread={} braked={})", compare.Found(), compare.Gone(), compare.MovedPieces(), compare.KnownPieces(),
				   compare.Rounds(), compare.Unread(), compare.BrakedBenches()) +
		       DescribeRacks() +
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
				out += std::format(" builder={} theirRef={:08X} theirPower={}", key.first, key.second, wanted ? (*wanted ? "on" : "off") : "unknown") + ShownPowerText(*a_ref);
				break;
			}
		}
		if (IsLightBase(*a_ref) && !IsCopy(a_ref)) {
			out += std::format(" lit={}", a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kLight) ? "yes" : "no");  // a lamp the plugins placed, or our own
		}
		if (BenchOf(*a_ref)) {
			const auto powered = PoweredHere(a_ref->GetFormID());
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
