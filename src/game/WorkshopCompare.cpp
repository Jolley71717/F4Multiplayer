#include "game/WorkshopShared.h"

// WorkshopSync's part for what nobody's workshop mode did: the pieces a script built or took away, and those the session still
// counts as ours that our world lacks.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// ---- Which of the pieces the session keeps as ours our world lacks (WorkshopAudit) ----------------------------

		// The world is settled enough to say what it lacks: the player in a cell, no loading screen or load under way, no
		// menu stopping the game, not the opening (a new game's world isn't the session's yet). As the session ends
		// (OnWorldGone, Reset) the list is gone already.
		bool AuditSettled()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && player->GetParentCell() && !Hud::LoadingScreenUp() && Hud::IsSettled() && !GameStop::Now() && !Story::InOpening();
		}

		// A frame's part of the audit: its time goes on while the world is settled, and a round of looks may run. What is
		// gone is reported, in line behind our other reports; a lost piece found standing is reported placed again.
		void AuditFrame(Clock::time_point a_now)
		{
			// A frame longer than this (a hitch, a save) counts as this: the audit's time is the world's, seen running.
			constexpr auto LONGEST_FRAME = std::chrono::milliseconds(250);
			const bool     settled = AuditSettled();
			WorkshopAudit::Round round;
			{
				std::scoped_lock l{ auditLock };
				TakeReported();
				const auto       last = std::exchange(lastAuditFrame, a_now);
				if (!settled) {
					return;
				}
				if (last) {
					auditClock += (std::min)(std::chrono::duration_cast<WorkshopAudit::Duration>(a_now - *last), std::chrono::duration_cast<WorkshopAudit::Duration>(LONGEST_FRAME));
				}
				AuditEngine engine;
				round = audit.Look(engine, auditClock);
			}
			for (const auto& item : round.found) {
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(item.refId) };
				const auto                             bench = SaveGuard::LookUp<RE::TESObjectREFR>(item.workshop);
				if (ref && bench && !RunByAnother(item.workshop) && ReportRef(ref.get(), bench, Protocol::WorkshopOp::kPlaced)) {
					REX::INFO("WorkshopSync: our world has {:08X} (base {:08X}) again, which it had lacked: reported placed, back for everyone", item.refId, item.base);
				}
			}
			if (round.gone.empty()) {
				return;
			}
			const auto& gone = round.gone;
			for (const auto& item : gone) {
				REX::INFO("WorkshopSync: our world has no {:08X} (base {:08X}) the session keeps as ours (a save from before it was built, or a script took it away): reported gone", item.refId,
					item.base);
				compare.Forget(item.refId);
				builtWalk.Forget(item.refId);
			}
			std::scoped_lock l{ outLock };
			for (std::size_t i = 0; i < gone.size(); i += Protocol::MAX_ACTORS_PER_PACKET) {
				const auto end = (std::min)(gone.size(), i + Protocol::MAX_ACTORS_PER_PACKET);
				if (!outgoing.Push({ Protocol::Encode(std::vector<Protocol::WorkshopItem>(gone.begin() + i, gone.begin() + end), Protocol::MessageType::kReportWorkshopGone), 0 })) {
					REX::WARN("WorkshopSync: {} reports wait to be sent; {} pieces our world lacks stay for the others until our next load", outgoing.Size(), gone.size() - i);
					break;
				}
			}
		}

		// ---- What a script builds, or takes away (BenchCompare): the host's game only ---------------------------------

		std::uint32_t staysSaid = 0, scrapsSaid = 0;  // lines in the log, ever (the first 64 of each)
		std::unordered_map<std::uint32_t, Clock::time_point> comparedSince;  // when each piece was last reported placed, for those lines

		struct CompareEngine
		{
			// The piece's links as the game keeps them, for a piece that reads as unlinked (issue 1458): every entry's keyword
			// and target, what the engine's own getter (+282F40, ID 2190303: a quest alias's links before the piece's) answers, and whether
			// the workbench still lists it. Tells a link that was cut from one we read wrong.
			static std::string LinksOf(RE::TESObjectREFR& a_ref, std::uint32_t a_bench)
			{
				std::string entries;
				if (const auto links = a_ref.extraList ? a_ref.extraList->GetByType<RE::ExtraLinkedRef>() : nullptr) {
					for (const auto& link : links->linkedRefs) {
						entries += std::format(" {:08X}>{:08X}", link.keyword ? link.keyword->GetFormID() : 0, LinkedTargets::TargetId(link));
					}
				}
				const auto keyword = RE::TESForm::GetFormByID<RE::BGSKeyword>(WORKSHOP_ITEM_KEYWORD);
				const auto engine = keyword ? LinkedTargets::Linked(a_ref, keyword) : nullptr;
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
				const auto children = bench && bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				bool       listed = false;
				if (children) {
					for (const auto& child : children->linkedChildren) {
						listed = listed || (child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD && child.REFR.get().get() == &a_ref);
					}
				}
				return std::format("links=[{} ] engineBench={:08X} listed={} alias={}", entries, engine ? engine->GetFormID() : 0, listed ? 1 : 0,
					a_ref.extraList && a_ref.extraList->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray) ? 1 : 0);
			}

			// What the comparison reads in a piece it reported, each part by itself, for the log.
			static std::string StateOf(const Protocol::WorkshopItem& a_item, std::uint32_t a_handle)
			{
				const auto        at = comparedSince.find(a_item.refId);
				const std::string age = at != comparedSince.end() ? std::format("{} s", std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - at->second).count()) : "unknown";
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_item.refId) };
				if (!ref) {
					return std::format("inMemory=0 sinceReport={}", age);
				}
				const auto piece = PieceOf(*ref);
				const auto own = ref->GetObjectReference();
				return std::format("inMemory=1 disabled={} deleted={} bench={:08X} (told {:08X}) buildable={} type={} base={:08X} (told {:08X}, its own {:08X}) handle={:08X} (told {:08X}) copy={} dropCopy={} {} sinceReport={}",
					ref->IsDisabled() ? 1 : 0, ref->IsDeleted() ? 1 : 0, piece.bench, a_item.workshop, piece.buildable ? 1 : 0, own ? static_cast<int>(own->GetFormType()) : -1, BaseIdOf(*ref), a_item.base,
					own ? own->GetFormID() : 0, ref->GetHandle().get_handle(), a_handle, piece.copy ? 1 : 0, Drops::IsCopyRef(a_item.refId) ? 1 : 0, LinksOf(*ref, a_item.workshop), age);
			}

			bool Settled(std::uint32_t a_bench)
			{
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
				const auto cell = bench ? bench->GetParentCell() : nullptr;
				if (!cell || !AuditSettled()) {
					return false;
				}
				// By where it stands: a workbench out of doors is persistent, and its own cell is the worldspace's.
				const auto where = cell->IsInterior() ? WorkshopCells::Interior(cell->GetFormID()) :
				                                        WorkshopCells::Where{ SpaceOf(cell), WorkshopCells::Grid(bench->data.location.x), WorkshopCells::Grid(bench->data.location.y) };
				std::scoped_lock l{ auditLock };
				return where.space != 0 && cellAges.Settled(where, auditClock);
			}

			std::optional<std::vector<std::uint32_t>> List(std::uint32_t a_bench)
			{
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
				const auto children = bench && bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					return std::nullopt;
				}
				std::vector<std::uint32_t> ids;
				for (const auto& child : children->linkedChildren) {
					if (child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD) {
						if (const auto ref = child.REFR.get(); ref && Protocol::IsRuntimeRef(ref->GetFormID())) {
							ids.push_back(ref->GetFormID());
						}
					}
				}
				return ids;
			}

			BenchCompare::Look Look(std::uint32_t a_id)
			{
				using BenchCompare::Seen;
				BenchCompare::Look                     look;
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!ref) {
					return look;
				}
				look.handle = ref->GetHandle().get_handle();
				if (InHand(look.handle) || GrabHolds(a_id) || IsPendingPiece(a_id)) {
					look.seen = Seen::kBusy;
					return look;
				}
				const auto base = ref->GetObjectReference();
				look.base = BaseIdOf(*ref);
				look.position[0] = ref->data.location.x;
				look.position[1] = ref->data.location.y;
				look.position[2] = ref->data.location.z;
				look.loose = ref->As<RE::Actor>() || (base && base->Is(RE::ENUM_FORM_ID::kMISC));
				if (look.base == 0) {
					look.seen = Seen::kBusy;  // (a templated turret whose templates can't be followed now)
				} else if (ref->IsDeleted() || IsCopy(ref.get()) || Drops::IsCopyRef(a_id)) {
					look.seen = Seen::kDeleted;
					look.deleted = ref->IsDeleted();
				} else if (!ref->GetParentCell()) {
					look.seen = Seen::kBusy;  // its cell is unloading: found by its ID for a moment yet, with no cell
				} else {
					look.seen = BuiltWalk::Built(PieceOf(*ref)) ? Seen::kStands : Seen::kOff;
				}
				return look;
			}

			bool Container(const Protocol::WorkshopItem& a_item)
			{
				const auto base = RE::TESForm::GetFormByID(a_item.base);
				return !base || base->Is(RE::ENUM_FORM_ID::kCONT);  // an object we can't tell may be one
			}

			void Stays(const Protocol::WorkshopItem& a_item, std::uint32_t a_handle)
			{
				if (staysSaid++ < 64) {
					REX::INFO("WorkshopSync: {} {:08X} reads as off, unlinked, changed or not in memory, but not deleted: it stays for the others. {}",
						Container(a_item) ? "container" : "piece", a_item.refId, StateOf(a_item, a_handle));
				}
			}

			void Braked(std::uint32_t a_bench, std::size_t a_off, std::size_t a_of)
			{
				REX::WARN("WorkshopSync: {} of the {} pieces reported at workbench {:08X} are switched off or unlinked at once, and none of them deleted: not reported gone, looked at again",
					a_off, a_of, a_bench);
			}

			bool Moved(std::uint32_t a_id)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				const auto                             bench = ref ? BenchOf(*ref) : nullptr;
				if (!bench || !ReportRef(ref.get(), bench, Protocol::WorkshopOp::kPlaced)) {
					return false;
				}
				SettleLater(ref.get(), bench);
				CheckWiresLater(ref.get(), bench);
				return true;
			}

			void New(std::uint32_t a_id)
			{
				if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) }) {
					if (const auto actor = ref->As<RE::Actor>(); actor && OursPutAway(*actor)) {
						return;  // a robot of ours put away, or about to be: out of the session (OfferBuilt)
					}
					if (const auto piece = PieceOf(*ref); SharesBuiltAt(piece.bench)) {
						builtWalk.OfferLate(piece);
					}
				}
			}

			bool Scrapped(const Protocol::WorkshopItem& a_item, std::uint32_t a_handle)
			{
				const auto state = StateOf(a_item, a_handle);
				if (!Push(a_item, a_handle)) {
					return false;
				}
				if (scrapsSaid++ < 64) {
					REX::INFO("WorkshopSync: {:08X} reported gone by the comparison with the workbench's list. {}", a_item.refId, state);
				}
				ForgetPlayed(a_item.refId);
				builtWalk.Forget(a_item.refId);
				std::scoped_lock l{ actorPiecesLock };
				actorPieces.erase(a_item.refId);
				return true;
			}

			void Missing(const Protocol::WorkshopItem& a_item)
			{
				std::scoped_lock l{ auditLock };
				TakeReported();
				audit.Add({ a_item });
			}
		};

		// Every game takes what it reported out of the inbox; only the host's compares.
		void CompareFrame(Clock::time_point a_now, bool a_host)
		{
			std::vector<std::pair<Protocol::WorkshopItem, std::uint32_t>> heard;
			{
				std::scoped_lock r{ reportedLock };
				heard.swap(compareInbox);
			}
			if (!a_host) {
				return;
			}
			for (const auto& [item, handle] : heard) {
				if (item.op != Protocol::WorkshopOp::kPlaced) {
					comparedSince.erase(item.refId);
				} else if (comparedSince.size() < BenchCompare::MAX_KNOWN || comparedSince.contains(item.refId)) {
					comparedSince[item.refId] = a_now;
				}
				compare.Reported(item, handle);
				if (item.op == Protocol::WorkshopOp::kScrapped) {
					builtWalk.Forget(item.refId);
				}
			}
			CompareEngine engine;
			compare.Frame(engine, powerBenches, a_now);
		}

		void ClearWalk()
		{
			compare.Clear();
			comparedSince.clear();
			{
				std::scoped_lock r{ reportedLock };
				compareInbox.clear();
			}
			attachedCells.clear();
			walk.Clear();
			builtWalk.Clear();
			builtWorld = 0;
		}

		// Queues the worldspace's persistent references (the workbenches are among them), until they have
		// been walked to the end, and the cells that attached since the last look.
		void QueueWalks(const std::vector<AttachedCell>& a_fresh)
		{
			const auto tes = RE::TES::GetSingleton();
			const auto world = tes && !tes->interiorCell ? tes->worldSpace : nullptr;
			if (world && world->persistentCell) {
				walk.QueueWorld(world->GetFormID());
			}
			for (const auto& cell : a_fresh) {
				walk.QueueCell(cell.id);
			}
		}

		// Walks some of the queued cells (a few hundred references a frame) and reports some of what was
		// found, at the walk's own pace.
		void WalkAndSend(Clock::time_point a_now, bool a_host)
		{
			WalkEngine engine{ .host = a_host };
			if (const auto round = walk.WalkSome(engine); round && (round->counts.deleted > 0 || round->counts.benches > 0)) {
				REX::INFO("WorkshopSync: walked {} references: {} switched off, {} of them deleted; {} new workbenches; {} scraps to report, {} in no build area seen",
					round->counts.refs, round->counts.disabled, round->counts.deleted, round->counts.benches, round->toSend, round->waiting);
			}
			const auto elapsed = lastSend == Clock::time_point{} ? 0.0 : std::chrono::duration<double>(a_now - lastSend).count();
			lastSend = a_now;
			walk.SendSome(engine, elapsed);
		}
	}
}
