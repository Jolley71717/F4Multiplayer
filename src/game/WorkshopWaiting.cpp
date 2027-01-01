#include "game/WorkshopShared.h"

#include "game/WorkshopSync.h"

// WorkshopSync's part for what a friend builds while the host is away from the settlement: it waits, and becomes the host's later.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// ---- What waits for the host, who is away from the settlement (WaitingOwn.h) -------------------------------

		SharedWorkshop::Pending PendingOf(const WaitingOwn::Piece& a_piece)
		{
			SharedWorkshop::Pending pending;
			pending.op = Protocol::WorkshopRequestOp::kBuild;
			pending.piece = a_piece.ref;
			pending.bench = a_piece.bench;
			pending.handle = a_piece.handle;
			pending.reported = true;
			pending.waited = true;
			pending.asked = a_piece.asked;
			if (!pending.asked) {
				pending.asked.emplace();
				pending.asked->base = a_piece.base;  // (an earlier run's: what StillPiece reads of it)
			}
			return pending;
		}

		// Nothing waits at the workbench any more: the next that does is said again.
		void WaitingSettled(std::uint32_t a_bench)
		{
			if (!waitingOwn.AnyAt(a_bench)) {
				waitingNotices.Settled(a_bench);
			}
		}

		// Destroyed here, which is reported as any piece of ours is.
		void WaitingGone(std::uint32_t a_id)
		{
			if (const auto piece = waitingOwn.TakeRef(a_id)) {
				waitingWords.erase(a_id);
				keptOwnPieces.erase(a_id);
				WaitingSettled(piece->bench);
			}
		}

		// The server's word that a request of ours waits (kWaits). A build stands as ours, reported, until the host's game makes
		// it; there is no end to that wait. Of anything else only the number is kept, for how it ends.
		void WaitsForHost(std::uint32_t a_seq, const SharedWorkshop::Pending& a_pending)
		{
			++waitsTold;
			REX::INFO("WorkshopSync: request {} ({}) at workbench {:08X} waits: the host isn't near the settlement", a_seq, Protocol::OpName(a_pending.op), a_pending.bench);
			if (a_pending.op != Protocol::WorkshopRequestOp::kBuild) {
				waitingEdits.insert_or_assign(a_seq, a_pending);
				if (a_pending.withdrawFor == 0) {
					Hud::Notify(Text::Get("workshop.shared.edit_waits"));
				}
				return;
			}
			const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_pending.piece) };
			const bool                             stands = ref && !ref->IsDeleted() && !ref->IsDisabled() && !IsCopy(ref.get());
			WaitingOwn::Piece                      piece{ a_pending.piece, a_pending.bench, a_pending.asked ? a_pending.asked->base : 0, a_pending.handle, a_seq, a_pending.asked };
			if (a_pending.asked) {
				piece.at = a_pending.asked->position;
			}
			if (a_pending.dropped || (ref && !StillPiece(a_pending, *ref)) || (ref && !stands)) {
				if (!stands) {
					ReportGone(piece);  // (its ID another's by now: that one's own request or report ends the wait)
				}
				return;
			}
			waitingOwn.Keep(piece);
			KeepOwn(a_pending);
			if (waitingNotices.SayWaits(a_pending.bench)) {
				Hud::Notify(Text::Get("workshop.shared.waits"));
			}
		}

		// The end of a build's wait, by its number. Made, or scrapped by another friend: done to our piece once it is here
		// (WaitingFrame). Refused: it stays ours for good.
		void WaitingAnswered(const Protocol::WorkshopAnswer& a_answer, const WaitingOwn::Piece& a_piece)
		{
			if (WaitingOwn::StillWaits(a_answer.why)) {
				return;  // (asked again after a link failure)
			}
			REX::INFO("WorkshopSync: request {} (build) at workbench {:08X}, which waited for the host: {}", a_answer.seq, a_piece.bench, Protocol::Name(a_answer.why));
			if (const auto state = WaitingOwn::WordOf(a_answer.why)) {
				// Where it stands now is where it was built: our player's moves of it were told (one since is put back: ActOnWord).
				Protocol::WaitingPiece word{ a_piece.ref, *state, a_piece.bench, a_piece.base, a_piece.at, a_piece.asked ? a_piece.asked->rotation : std::array<float, 3>{}, a_answer.refId };
				if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_piece.ref); ref && !ref->IsDeleted() && !Held(*ref)) {
					const auto at = TransformOf(*ref);
					word.position = std::to_array(at.position);
					word.rotation = std::to_array(at.rotation);
				}
				waitingWords.insert_or_assign(a_piece.ref, WaitingWord{ word, a_answer.playerId });
				return;
			}
			const auto bench = a_piece.bench;
			waitingOwn.TakeRef(a_piece.ref);  // (a_piece is the caller's own)
			WaitingSettled(bench);
			++answersRefused;
			const auto verdict = SharedWorkshop::Judge(Protocol::WorkshopRequestOp::kBuild, a_answer.why);
			if (verdict.benchNotOwned || SharedWorkshop::LacksBench(a_answer.why, a_answer.refId, bench)) {
				NoteNotOwned(bench);
			}
			if (verdict.notice) {
				NotifyAnswer(verdict.notice, a_answer.why, a_answer.refId);
			}
		}

		// ...and an edit's or a wire's. Quiet: the player asked long ago, and what came of it is seen on the piece. A move refused
		// says why the copy goes back.
		void WaitingEditAnswered(const Protocol::WorkshopAnswer& a_answer)
		{
			if (WaitingOwn::StillWaits(a_answer.why)) {
				return;
			}
			const auto pending = std::move(waitingEdits.extract(a_answer.seq).mapped());
			if (pending.withdrawFor != 0) {
				WithdrawAnswered(a_answer.seq, a_answer.why, pending);
				return;
			}
			if (pending.op == Protocol::WorkshopRequestOp::kMove) {
				AnsweredMove(a_answer.seq, a_answer.why, pending, a_answer.refId);
				return;
			}
			++(a_answer.why == Protocol::WorkshopAnswer::Why::kApplied ? answersApplied : answersRefused);
			REX::INFO("WorkshopSync: request {} ({}) at workbench {:08X}, which waited for the host: {}", a_answer.seq, Protocol::OpName(pending.op), pending.bench, Protocol::Name(a_answer.why));
		}

		// Whether our world has the piece, as the audit judges it.
		WorkshopAudit::Seen LookFor(const Protocol::WorkshopItem& a_item)
		{
			std::scoped_lock l{ auditLock };
			AuditEngine      engine;
			return engine.Look(a_item);
		}

		// The server's word of a piece, done to ours (WaitingOwn::OnWord). False: not yet (not loaded here, in the player's
		// hands, or its own request not answered).
		bool ActOnWord(const WaitingWord& a_word)
		{
			const auto& word = a_word.piece;
			if (IsPendingPiece(word.refId)) {
				return false;
			}
			const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(word.refId) };
			WaitingOwn::Piece                      piece{ word.refId, word.workshop, word.base, 0, 0, std::nullopt, word.position };
			WaitingOwn::Found                      found;
			if (ref && !ref->IsDeleted() && !ref->IsDisabled()) {
				const auto linked = BenchOf(*ref);
				found = { true, IsCopy(ref.get()), BaseIdOf(*ref), linked ? linked->GetFormID() : 0, TransformOf(*ref) };
				piece.handle = ref->GetHandle().get_handle();
				piece.at = std::to_array(found.at.position);
			} else {
				Protocol::WorkshopItem item;
				item.refId = word.refId;
				item.base = word.base;
				item.workshop = word.workshop;
				std::ranges::copy(word.position, item.position);
				if (!waitingAbsent.Gone(word.refId, ref ? WorkshopAudit::Seen::kGone : LookFor(item), auditClock)) {
					return false;
				}
			}
			const auto known = waitingOwn.Find(word.refId);
			if (known) {
				piece.seq = known->seq;
				piece.asked = known->asked;
			}
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(word.workshop);
			switch (WaitingOwn::OnWord(word, found, known != nullptr)) {
			case WaitingOwn::Do::kNothing:
				return true;
			case WaitingOwn::Do::kKeep:
			case WaitingOwn::Do::kMove:  // (only our own player moves it, and their report is on its way: where it stands is right)
				if (!known) {
					waitingOwn.Keep(piece);
				}
				if (!keptOwnPieces.contains(word.refId)) {
					KeepOwn(PendingOf(piece));  // (recognised is not reported yet, nor kept from being put away)
				}
				return true;
			case WaitingOwn::Do::kAdopt:
			{
				// Moved by our player after the host's game made it: the host's stands where it was made, or where its report has
				// put the copy that ours takes the place of.
				const Key hosts{ a_word.host, word.made };
				auto      place = found.at;
				std::ranges::copy(word.position, place.position);
				std::ranges::copy(word.rotation, place.rotation);
				if (const auto it = copies.find(hosts); it != copies.end()) {
					if (const auto copy = Live(it->second, true)) {
						place = TransformOf(*copy);
					}
				}
				if (!Adopt(PendingOf(piece), hosts)) {
					return false;
				}
				if (IsCopy(ref.get())) {
					++waitedAdopted;
					if (!WorkshopMove::Same(TransformOf(*ref), place)) {
						PlaceCopy(*ref, place);
						REX::INFO("WorkshopSync: our copy {:08X} put where the host's piece stands: {}", word.refId, PlaceText(place));
					}
				}
				waitingOwn.TakeRef(word.refId);
				WaitingSettled(word.workshop);
				return true;
			}
			case WaitingOwn::Do::kRemove:
				if (Held(*ref)) {
					return false;
				}
				REX::INFO("WorkshopSync: our {:08X} at workbench {:08X}, which waited for the host, was scrapped by another friend: it goes", word.refId, word.workshop);
				waitingOwn.TakeRef(word.refId);
				WaitingSettled(word.workshop);
				keptOwnPieces.erase(word.refId);
				ReportRef(ref.get(), bench, Protocol::WorkshopOp::kScrapped);
				DropPending(PendingOf(piece), "scrapped by another friend");
				if (bench) {
					RecountBench(*bench);
				}
				++waitedRemoved;
				return true;
			case WaitingOwn::Do::kSayGone:
				waitingOwn.TakeRef(word.refId);
				WaitingSettled(word.workshop);
				keptOwnPieces.erase(word.refId);
				ReportGone(piece);
				return true;
			}
			return true;
		}

		// All of the server's words whose pieces are here, before any is acted on (WaitingOwn::Recognise). No report: a book entry each.
		void RecogniseWaiting()
		{
			std::vector<Protocol::WaitingPiece> named;
			named.reserve(waitingWords.size());
			for (const auto& [id, word] : waitingWords) {
				named.push_back(word.piece);
			}
			WaitingOwn::Recognise(waitingOwn, named, [](const Protocol::WaitingPiece& a_word) -> std::optional<std::pair<WaitingOwn::Found, std::uint32_t>> {
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_word.refId) };
				if (!ref || ref->IsDeleted() || ref->IsDisabled() || Held(*ref)) {
					return std::nullopt;
				}
				const auto linked = BenchOf(*ref);
				return std::pair{ WaitingOwn::Found{ true, IsCopy(ref.get()), BaseIdOf(*ref), linked ? linked->GetFormID() : 0, TransformOf(*ref) }, ref->GetHandle().get_handle() };
			});
		}

		// Some of the server's words and of the pieces that wait, looked at in turn while the world is settled.
		void WaitingFrame(Clock::time_point a_now)
		{
			if (a_now < nextWaitingLook || (waitingWords.empty() && waitingAgain.empty() && waitingOwn.Size() == 0) || !AuditSettled()) {
				return;
			}
			nextWaitingLook = a_now + WAITING_LOOK_EVERY;
			const auto asks = (std::min)(waitingAgain.size(), WAITING_PER_LOOK);
			for (std::size_t i = 0; i < asks; ++i) {
				if (waitingOwn.FindNumber(waitingAgain[i].seq)) {
					PushShared(waitingAgain[i]);
					++requestsResent;
				}
			}
			waitingAgain.erase(waitingAgain.begin(), waitingAgain.begin() + static_cast<std::ptrdiff_t>(asks));
			RecogniseWaiting();
			std::vector<std::uint32_t> words;
			for (auto it = waitingWords.lower_bound(waitingWordCursor); it != waitingWords.end() && words.size() < WAITING_PER_LOOK; ++it) {
				words.push_back(it->first);
			}
			waitingWordCursor = words.size() < WAITING_PER_LOOK ? 0 : words.back() + 1;
			for (const auto id : words) {
				// (What is done to one may end another's wait: looked up again, and a copy of it used.)
				if (const auto it = waitingWords.find(id); it != waitingWords.end()) {
					if (const auto word = it->second; ActOnWord(word)) {
						waitingWords.erase(id);
					}
				}
			}
			for (const auto& piece : waitingOwn.Some(waitingCursor, WAITING_PER_LOOK)) {
				if (waitingWords.contains(piece.ref) || !waitingOwn.Find(piece.ref)) {
					continue;
				}
				Protocol::WorkshopItem item;
				item.refId = piece.ref;
				item.base = piece.base;
				item.workshop = piece.bench;
				std::ranges::copy(piece.at, item.position);
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(piece.ref) };
				const auto                             seen = ref && ref->IsDisabled() ? WorkshopAudit::Seen::kGone : LookFor(item);
				if (seen == WorkshopAudit::Seen::kStands && ref) {
					const auto at = TransformOf(*ref);
					waitingOwn.Seen(piece.ref, std::to_array(at.position), ref->GetHandle().get_handle());
				}
				if (waitingAbsent.Gone(piece.ref, seen, auditClock)) {
					// Gone with what it stood on, which the game tells nobody of.
					waitingOwn.TakeRef(piece.ref);
					WaitingSettled(piece.bench);
					keptOwnPieces.erase(piece.ref);
					ReportGone(piece);
				}
			}
		}

		// The link went, or the world: the server names what waits in this world again once it knows whose world it is.
		void ForgetWaitingWords()
		{
			waitingWords.clear();
			waitingEdits.clear();
			waitingAgain.clear();
			waitingAbsent.Clear();
		}

		void ForgetWaiting()  // the session is over, or another
		{
			ForgetWaitingWords();
			waitingOwn.Clear();
			waitingNotices.Clear();
		}

		// A build kept back goes to the host now (its components were paid, or the wait for that is over), from where the
		// piece stands now. Gone meanwhile (the player scrapped or stored it while it waited): nothing is asked.
		void SendHeld(HeldBuild& a_held, const char* a_why)
		{
			const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_held.piece) };
			auto&                                  request = a_held.request;
			const auto                             pending = requests.Find(request.seq);
			if (!ref || ref->IsDeleted() || IsCopy(ref.get()) || !pending || pending->dropped || !StillPiece(*pending, *ref, request.base) ||
				!requests.Sent(request.seq, Clock::now())) {
				requests.Take(request.seq);
				REX::INFO("WorkshopSync: request {} for our {:08X}, kept back, is not asked: the piece is gone", request.seq, a_held.piece);
				return;
			}
			auto moved = request;
			moved.position = { ref->data.location.x, ref->data.location.y, ref->data.location.z };
			moved.rotation = { ref->data.angle.x, ref->data.angle.y, ref->data.angle.z };
			moved.scale = ref->refScale / 100.0f;
			const auto& sent = Protocol::IsValid(moved) ? moved : request;
			PushShared(sent);
			requests.Asked(request.seq, sent);
			++requestsSent;
			REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X} asked of the host as request {} ({})", a_held.piece, request.base, request.workshop, request.seq, a_why);
		}

		// The build Storage followed stands: asked of the host now.
		void SettleHeld(std::uint32_t a_piece)
		{
			const auto it = std::ranges::find(heldBuilds, a_piece, &HeldBuild::piece);
			if (it == heldBuilds.end()) {
				return;
			}
			auto held = std::move(*it);
			heldBuilds.erase(it);
			SendHeld(held, "its components are settled");
		}

		// The builds kept back longer than HELD_BUILD_WAIT (or all of them) go to the host as they are.
		void ReleaseHeld(Clock::time_point a_now, bool a_all, const char* a_why)
		{
			for (std::size_t i = 0; i < heldBuilds.size();) {
				if (!a_all && a_now - heldBuilds[i].since < HELD_BUILD_WAIT) {
					++i;
					continue;
				}
				auto held = std::move(heldBuilds[i]);
				heldBuilds.erase(heldBuilds.begin() + static_cast<std::ptrdiff_t>(i));
				SendHeld(held, a_why);
			}
		}

		// A copy of the host's piece the player confirmed to scrap (the engine's own confirmation said Yes): asked of the host as
		// a numbered request, never scrapped here (the host's scrap of its piece comes back as its scrapped report, which takes
		// the copy away). On the main thread (the confirmation's callback). A copy that can't be asked for stands as it was.
		void AskScrap(RE::TESObjectREFR& a_copy)
		{
			MainThread::Assert("WorkshopSync::AskScrap");
			const auto id = a_copy.GetFormID();
			const auto key = KeyOfCopy(id);
			const auto benchId = BenchOfCopy(a_copy);
			if (IsPendingPiece(id)) {
				Hud::Notify(Text::Get("workshop.shared.scrap_pending"));
				return;
			}
			if (!HandsOver() || !EditAllowed() || !key || benchId == 0 || taught.IsNotOwned(benchId)) {
				Hud::Notify(Text::Get("workshop.shared.scrap_refused"));
				REX::INFO("WorkshopSync: the scrap of our copy {:08X} not asked ({})", id, WhyNotAdmitted(a_copy));
				return;
			}
			const auto seq = requests.Open(Protocol::WorkshopRequestOp::kScrap, id, benchId, Clock::now(), HandleOf(id));
			if (!seq) {
				Hud::Notify(Text::Get("workshop.shared.scrap_refused"));
				return;
			}
			MarkAsked(id, Protocol::WorkshopRequestOp::kScrap);
			Protocol::WorkshopRequest request;
			request.seq = *seq;
			request.op = Protocol::WorkshopRequestOp::kScrap;
			request.workshop = benchId;
			request.target = key->second;
			PushShared(request);
			requests.Asked(*seq, request, sessionWords.Of(key->first, key->second));  // asked again if the link fails before its answer
			scrapsAsked.fetch_add(1);
			REX::INFO("WorkshopSync: the scrap of our copy {:08X} of player {}'s {:08X} at workbench {:08X} asked of the host as request {} (nothing scrapped here)", id, key->first,
				key->second, benchId, *seq);
		}
	}
}
