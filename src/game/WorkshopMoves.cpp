#include "game/WorkshopShared.h"

#include "game/WorkshopSync.h"

// WorkshopSync's part for a friend moving one of the host's pieces: picked up, put down and asked of the host.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
	namespace Parts
	{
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
					return SharedWorkshop::WireEnd::kPlaced;  // (whose: EndKeyOf)
				}
			}
			return waitingOwn.Find(a_id) ? SharedWorkshop::WireEnd::kWaits : SharedWorkshop::WireEnd::kOurs;
		}

		// Whose piece a wire's end is, and what its builder's game calls it: a copy's key, or the host's for a placed piece of its
		// settlement (the same reference there). None for ours.
		std::optional<Key> EndKeyOf(std::uint32_t a_id, std::uint32_t a_bench)
		{
			if (WireEndOf(a_id, a_bench) == SharedWorkshop::WireEnd::kPlaced) {
				return Key{ SharedWorkshop::OwnerOfPlaced(RunnerOf(a_bench), hostId.load()), a_id };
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
	}
}
