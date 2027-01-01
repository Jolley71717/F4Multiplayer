#include "game/WorkshopShared.h"

// WorkshopSync's part for the engine's picks in workshop mode: a friend's copy under the crosshair highlighted, wired, stored,
// scrapped and selected as a piece of our own, and the watch that says what a pick hit.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// ---- The pick watch: what the general pick's ray hit, frame by frame (on whatever thread the job runs) -------------
		enum class HitVerdict : std::uint8_t
		{
			kNoRef,        // a body no reference owns (the search ends there if it is static or terrain)
			kSkipped,      // never asked the pick test: the player, a marker, a primitive, a trigger, or the search had ended
			kStandIn,      // a friend's stand-in, named the player to the engine: passed by as the player is
			kBlocked,      // the pick test refused it (the keyword; not a copy we admit): the search ends here
			kTested,       // the pick test let it through, then the filter wasn't asked (should not happen)
			kAdmitted,     // a copy the pick test let through
			kFilterNo,     // the general filter refused it: the search ends here
			kOtherBench,   // ... a copy the test admitted, of another workbench than the open one: not admitted, the search ends
			kPicked,       // the general filter took it: the highlight
			kPickedCopy,   // ... a copy the filter refused, admitted at the filter's call
		};
		struct PickHit
		{
			std::uint32_t ref = 0;
			std::uint32_t body = 0;
			bool          blockedKeyword = false;
			HitVerdict    verdict = HitVerdict::kSkipped;
		};
		// One of the cast's hits, as the collector holds them (sorted near to far), whether or not the search reached it.
		struct CastHit
		{
			std::uint32_t body = 0;
			std::uint32_t ref = 0;   // FindBodyIdRef's answer, asked by the watch (0: none, or not asked: a trigger)
			std::uint8_t  layer = 0;
			float         distance = 0.0f;  // from the ray's start, game units
		};
		struct PickRun
		{
			RE::NiPoint3                 from{};
			RE::NiPoint3                 dir{};
			std::uint32_t                cell = 0;
			void*                        world = nullptr;  // the cell's hknpBSWorld (only while a piece is watched)
			std::array<PickHit, 8>       hits{};
			std::uint32_t                count = 0;  // hits the search reached (FindBodyIdRef's calls; only the first hits.size() kept)
			std::array<CastHit, 12>      cast{};
			std::int32_t                 castCount = -1;  // the cast's hits, all of them (-1: not read)
			std::uint32_t                picked = 0;
			std::chrono::steady_clock::time_point at{};
		};
		thread_local PickRun*      currentPick = nullptr;  // set by GeneralPickHook (or WirePickHook) for the call's length
		// Each pick's last run, and its watch's last line (under pickLock).
		struct PickRecord
		{
			PickRun                               last;
			std::string                           logged;
			std::chrono::steady_clock::time_point loggedAt{};
		};
		std::mutex                 pickLock;
		PickRecord                 generalPick;            // under pickLock
		PickRecord                 wirePick;               // under pickLock
		std::atomic<std::uint32_t> wirePickRuns{ 0 };      // the wire pick's calls (each frame the placement item is a wire)
		std::atomic<std::uint32_t> wireTargets{ 0 };       // ... that found a second end the wire filter passed
		std::atomic<std::uint32_t> wireFilterCopyNo{ 0 };   // copies the wire filter refused (the first few logged, with why)
		std::atomic<std::uint32_t> wireFilterCopyYes{ 0 };  // ... and admitted, each frame one is the target (the first few logged)
		std::atomic<std::uint32_t> scrapKeys{ 0 };         // the Scrap key's scrap test asked (the gate before it open)
		std::atomic<std::uint32_t> scrapKeyNo{ 0 };        // ... and the engine's test said no
		std::atomic<std::uint32_t> pickWatch{ 0 };     // wsmode pick <ref>: that reference watched, its runs logged
		std::atomic<std::uint32_t> pickRuns{ 0 };      // the general pick's calls (each frame workshop mode is up and idle)
		std::atomic<std::uint32_t> pickCopyHits{ 0 };  // ray hits on a copy (a body of one, whatever came of it)
		std::atomic<std::uint32_t> pickCopyRefused{ 0 };  // ... that the pick test refused (not admitted: why is logged)
		std::atomic<std::uint32_t> filterAdmitted{ 0 };   // admitted copies the general filter refused, admitted at its call
		std::atomic<std::uint32_t> filterOtherBench{ 0 };  // ... not admitted there: another workbench's copy than the open one
		std::atomic<std::uint32_t> standInsPassed{ 0 };   // hits on a friend's stand-in, passed by as the player (either pick)

		// The pick watch's record of this call (GeneralPickHook), the latest hit of that reference.
		PickHit* PickHitOf(std::uint32_t a_ref)
		{
			if (!currentPick) {
				return nullptr;
			}
			const auto kept = (std::min)(currentPick->count, static_cast<std::uint32_t>(currentPick->hits.size()));
			for (auto i = kept; i > 0; --i) {
				if (currentPick->hits[i - 1].ref == a_ref) {
					return &currentPick->hits[i - 1];
				}
			}
			// A door's linked reference stands in for it: noted as its own hit while there is room. Past the kept hits a test or
			// filter call on one of them is no new hit, so nothing is counted for it (the count is FindBodyIdRef's calls).
			if (currentPick->count < currentPick->hits.size()) {
				auto& hit = currentPick->hits[currentPick->count++];
				hit.ref = a_ref;
				return &hit;
			}
			return nullptr;
		}

		bool PickBlockedHook(RE::TESObjectREFR& a_ref)
		{
			// A piece put away for the session is not to be picked (hidden: nothing to aim at).
			const bool away = putAway.Has(a_ref.GetFormID()) || WorkshopCleared::Hides(a_ref.GetFormID());
			const bool blocked = originalIsBlocked(a_ref) || away;
			const bool admit = blocked && !away && AdmitsCopy(a_ref);
			if (const auto hit = PickHitOf(a_ref.GetFormID())) {
				hit->verdict = !blocked ? HitVerdict::kTested : admit ? HitVerdict::kAdmitted : HitVerdict::kBlocked;
			}
			if (!blocked) {
				return false;
			}
			if (!admit) {
				if (currentPick && IsCopy(&a_ref) && pickCopyRefused.fetch_add(1) < 3) {
					REX::INFO("WorkshopSync: workshop mode's pick reached copy {:08X} and its test refused it: {}", a_ref.GetFormID(), WhyNotAdmitted(a_ref));
				}
				return true;
			}
			picksAdmitted.fetch_add(1);
			return false;
		}

		// Each body the pick's cast hit, as the engine names its reference (the general pick's and the wire pick's calls). A
		// friend's stand-in is named the player: the engine passes the player by (by address), and would otherwise refuse the
		// stand-in at its filter and end the general pick's search there, hiding every piece behind it (or every piece at all,
		// with the stand-in on the player's own spot).
		RE::TESObjectREFR* PickHitHook(void* a_world, std::uint32_t a_body)
		{
			auto       ref = originalFindBodyRef(a_world, a_body);
			const bool standIn = ref && IsStandIn(*ref);
			if (currentPick) {
				if (currentPick->count < currentPick->hits.size()) {
					auto& hit = currentPick->hits[currentPick->count];
					hit.ref = ref ? ref->GetFormID() : 0;
					hit.body = a_body;
					hit.blockedKeyword = ref && Blocked(*ref);
					hit.verdict = standIn ? HitVerdict::kStandIn : ref ? HitVerdict::kSkipped : HitVerdict::kNoRef;
				}
				++currentPick->count;
				if (ref && Blocked(*ref) && IsCopy(ref)) {
					pickCopyHits.fetch_add(1);
				}
			}
			if (standIn) {
				if (const auto player = RE::PlayerCharacter::GetSingleton()) {
					if (standInsPassed.fetch_add(1) < 3) {
						REX::INFO("WorkshopSync: workshop mode's pick passed by a friend's stand-in ({:08X}, body {}) as it passes the player", ref->GetFormID(), a_body);
					}
					ref = player;
				}
			}
			return ref;
		}

		// The general filter, at the pick's call: a copy the pick test admitted is admitted here too, when it belongs to the
		// workbench workshop mode is open at (the filter's build-area test, which a copy of another of the host's settlements
		// in the ray's reach would fail).
		bool PickFilterHook(void* a_lambda, RE::TESObjectREFR& a_ref)
		{
			bool       pass = originalGeneralFilter(a_lambda, a_ref);
			const auto hit = PickHitOf(a_ref.GetFormID());
			if (pass) {
				if (hit) {
					hit->verdict = HitVerdict::kPicked;
				}
			} else if (AdmitsCopy(a_ref)) {
				const auto bench = BenchOfCopy(a_ref);
				const auto open = OpenBench();
				if (bench != 0 && bench == open) {
					pass = true;
					if (hit) {
						hit->verdict = HitVerdict::kPickedCopy;
					}
					if (filterAdmitted.fetch_add(1) < 3) {
						REX::INFO("WorkshopSync: workshop mode's general filter refused copy {:08X} (no workshop item of ours); admitted at its call", a_ref.GetFormID());
					}
				} else {
					if (hit) {
						hit->verdict = HitVerdict::kOtherBench;
					}
					if (filterOtherBench.fetch_add(1) < 3) {
						REX::INFO("WorkshopSync: workshop mode's general filter refused copy {:08X} of workbench {:08X}, and so do we: workshop mode is open at {:08X}", a_ref.GetFormID(), bench, open);
					}
				}
			} else if (hit) {
				hit->verdict = HitVerdict::kFilterNo;
			}
			if (pass && currentPick) {
				currentPick->picked = a_ref.GetFormID();
			}
			return pass;
		}

		const char* VerdictName(HitVerdict a_verdict)
		{
			switch (a_verdict) {
			case HitVerdict::kNoRef:
				return "no-ref";
			case HitVerdict::kSkipped:
				return "skipped";
			case HitVerdict::kStandIn:
				return "stand-in";
			case HitVerdict::kOtherBench:
				return "other-bench";
			case HitVerdict::kBlocked:
				return "blocked";
			case HitVerdict::kTested:
				return "tested";
			case HitVerdict::kAdmitted:
				return "admitted";
			case HitVerdict::kFilterNo:
				return "filter-no";
			case HitVerdict::kPicked:
				return "picked";
			case HitVerdict::kPickedCopy:
				return "picked-copy";
			}
			return "?";
		}

		// "N hits: ref:verdict ..." (a body with no reference by its id), near to far as the cast sorted them.
		std::string DescribeHits(const PickRun& a_run)
		{
			std::string out = std::format("{} hits:", a_run.count);
			const auto  kept = (std::min)(a_run.count, static_cast<std::uint32_t>(a_run.hits.size()));
			for (std::uint32_t i = 0; i < kept; ++i) {
				const auto& hit = a_run.hits[i];
				if (hit.ref) {
					out += std::format(" {:08X}{}:{}", hit.ref, hit.blockedKeyword ? "(blocked)" : "", VerdictName(hit.verdict));
				} else {
					out += std::format(" body{}:{}", hit.body, VerdictName(hit.verdict));
				}
			}
			return out;
		}

		// "cast N hits: b<body>[=<ref>]:L<layer>@<distance> ...": every hit of the cast, near to far, whether the search reached
		// it or not (a reference only while a piece is watched; a trigger's body never asked).
		std::string DescribeCast(const PickRun& a_run)
		{
			if (a_run.castCount < 0) {
				return "cast: no hits (or its sort unhooked)";
			}
			std::string out = std::format("cast {} hits:", a_run.castCount);
			const auto  kept = (std::min)(static_cast<std::size_t>(a_run.castCount), a_run.cast.size());
			for (std::size_t i = 0; i < kept; ++i) {
				const auto& hit = a_run.cast[i];
				out += hit.ref ? std::format(" b{}={:08X}:L{}@{:.0f}", hit.body, hit.ref, hit.layer, hit.distance) : std::format(" b{}:L{}@{:.0f}", hit.body, hit.layer, hit.distance);
			}
			if (static_cast<std::size_t>(a_run.castCount) > kept) {
				out += " ...";
			}
			return out;
		}

		// The cast's collector, sorted (the pick's call at +0x3ED, right before its search): the watch reads every hit.
		void PickSortHook(void* a_collector)
		{
			originalPickSort(a_collector);
			const auto run = currentPick;
			if (!run || !a_collector) {
				return;
			}
			const auto         collector = static_cast<const std::byte*>(a_collector);
			const std::byte*   hits = nullptr;
			std::int32_t       count = 0;
			std::memcpy(&hits, collector + CAST_HITS, sizeof(hits));
			std::memcpy(&count, collector + CAST_COUNT, sizeof(count));
			run->castCount = (std::max)(count, 0);
			if (!hits || count <= 0) {
				return;
			}
			const auto kept = (std::min)(static_cast<std::size_t>(count), run->cast.size());
			for (std::size_t i = 0; i < kept; ++i) {
				const auto    hit = hits + i * CAST_STRIDE;
				float         fraction = 0.0f;
				std::uint32_t filter = 0;
				auto&         c = run->cast[i];
				std::memcpy(&fraction, hit + CAST_FRACTION, sizeof(fraction));
				std::memcpy(&c.body, hit + CAST_BODY, sizeof(c.body));
				std::memcpy(&filter, hit + CAST_FILTER, sizeof(filter));
				c.layer = static_cast<std::uint8_t>(filter & 0x7F);
				c.distance = fraction * CAST_REACH;
				// The search's own lookup, after the cast let go of the world as the search's calls are (a trigger never asked).
				if (run->world && originalFindBodyRef && c.layer != 12) {
					const auto ref = originalFindBodyRef(run->world, c.body);
					c.ref = ref ? ref->GetFormID() : 0;
				}
			}
		}

		// One run of a pick (the general pick, or the wire pick): its ray and hits recorded in a_record; with a reference watched,
		// the run logged when what the search reached changes, and again every 2 s while it doesn't (at most four lines a second).
		void WatchPick(GeneralPickFn a_original, void* a_lambda, RE::Workshop::ContextData& a_context, bool a_general, PickRecord& a_record, const char* a_what)
		{
			const auto watched = pickWatch.load();
			PickRun    run;
			run.from = a_context.lookPos;
			run.dir = a_context.lookDir;
			run.cell = a_context.parentCell ? a_context.parentCell->GetFormID() : 0;
			if (watched && a_context.parentCell) {
				if (const auto world = a_context.parentCell->GetbhkWorld()) {
					run.world = world->m_worldNP.get();  // what the pick casts through ([bhkWorld+0x60], as it reads it)
				}
			}
			run.at = std::chrono::steady_clock::now();
			currentPick = &run;
			a_original(a_lambda, a_context, a_general);
			currentPick = nullptr;
			run.world = nullptr;
			std::scoped_lock l{ pickLock };
			a_record.last = run;
			if (watched == 0) {
				return;
			}
			auto hits = DescribeHits(run);
			if ((hits == a_record.logged && run.at - a_record.loggedAt < std::chrono::seconds(2)) || run.at - a_record.loggedAt < std::chrono::milliseconds(250)) {
				return;
			}
			REX::INFO("WorkshopSync: {} watch {:08X}: ray from ({:.0f}, {:.0f}, {:.0f}) along ({:.3f}, {:.3f}, {:.3f}) in cell {:08X}; {}; picked {:08X}; {}", a_what, watched, run.from.x,
				run.from.y, run.from.z, run.dir.x, run.dir.y, run.dir.z, run.cell, hits, run.picked, DescribeCast(run));
			a_record.logged = std::move(hits);
			a_record.loggedAt = run.at;
		}

		// The general pick (each frame workshop mode is up and idle).
		void GeneralPickHook(void* a_lambda, RE::Workshop::ContextData& a_context, bool a_general)
		{
			WatchPick(originalGeneralPick, a_lambda, a_context, a_general, generalPick, "pick");
			pickRuns.fetch_add(1);
		}

		// The wire pick (each frame the placement item is a wire: one held, or one highlighted at idle): what it reached for the
		// wire's second end, and what it took (picked: the wire filter passed it, the target).
		void WirePickHook(void* a_lambda, RE::Workshop::ContextData& a_context, bool a_general)
		{
			WatchPick(originalWirePick, a_lambda, a_context, a_general, wirePick, "wire pick");
			wirePickRuns.fetch_add(1);
		}

		// The wire filter's tests of this reference as the engine reads them, and so why it refused it: no wire end for anyone
		// (neither test passes: the base can't take a wire, in any game, copy or not), or one the bench's grids already connect
		// to the wire's first end.
		std::string WireEndParts(const RE::TESObjectREFR& a_ref, bool a_refused)
		{
			static REL::Relocation<RE::BGSKeyword**>     keyword{ POWER_KEYWORD };
			static REL::Relocation<RE::ObjectRefHandle*> firstEnd{ WIRE_FIRST_END };
			const auto                                   values = RE::ActorValue::GetSingleton();
			const auto                                   info = values ? values->workshopPowerConnection : nullptr;
			const auto                                   from = firstEnd->get();
			const auto                                   base = a_ref.GetObjectReference();
			const float                                  connection = info ? a_ref.GetActorValue(*info) : 0.0f;
			const bool                                   powerKeyword = *keyword && static_cast<const RE::IKeywordFormBase&>(a_ref).HasKeyword(*keyword);
			const char* why = !a_refused                     ? "a wire end"
			                  : connection == 0 && !powerKeyword ? "no wire end in any game: its base has neither the workshopPowerConnection value nor the power keyword"
			                                                     : "the bench's grids connect it to the first end already";
			return std::format("{} (base={:08X} powerConnection={} powerKeyword={} firstEnd={:08X})", why, base ? base->GetFormID() : 0, info ? std::format("{:.0f}", connection) : "?",
				powerKeyword, from ? from.get()->GetFormID() : 0);
		}

		// The wire filter, at the wire pick's call: watched (its verdict on each hit, the target), never changed. A copy is
		// judged by the engine's own rule, as the host's own piece would be: one that can take a wire passes (counted, the
		// first few logged as admitted), one that can't is refused (counted, the first few logged with why).
		bool WireFilterHook(void* a_lambda, RE::TESObjectREFR& a_ref)
		{
			const bool pass = originalWireFilter(a_lambda, a_ref);
			if (const auto hit = PickHitOf(a_ref.GetFormID())) {
				hit->verdict = pass ? HitVerdict::kPicked : HitVerdict::kFilterNo;
			}
			if (pass) {
				if (currentPick) {
					currentPick->picked = a_ref.GetFormID();
				}
				wireTargets.fetch_add(1);
				if (IsCopy(&a_ref) && wireFilterCopyYes.fetch_add(1) < 5) {
					REX::INFO("WorkshopSync: workshop mode's wire filter admitted copy {:08X} as the wire's second end: {}", a_ref.GetFormID(), WireEndParts(a_ref, false));
				}
			} else if (IsCopy(&a_ref) && wireFilterCopyNo.fetch_add(1) < 5) {
				REX::INFO("WorkshopSync: workshop mode's wire filter refused copy {:08X} as the wire's second end: {}", a_ref.GetFormID(), WireEndParts(a_ref, true));
			}
			return pass;
		}

		// The Store hint on a copy (every frame), and the store request's own test before its yes/no box: the engine's own test
		// when the host allows a friend's store, as for any piece (a copy's base is its builder's); refused silently when the
		// host's setting is off, and on a copy of the host's wire (not served, as a scrap of one isn't). The key itself (the
		// menu's Cancel, StoreKeyHook) says why.
		bool CanStoreHook(RE::TESObjectREFR& a_ref)
		{
			if (AdmitsCopy(a_ref)) {
				if (!EditAllowed()) {
					return false;
				}
				if (IsWire(a_ref.GetObjectReference())) {
					return true;  // no recipe makes a wire, so the engine's test says no; the key asks the host (WireKeyAsk)
				}
			}
			return originalCanStore(a_ref);
		}

		// The engine's own store test, Workshop::CanStoreRef (the function itself, not the patched calls of it): what the host's
		// game asks of its piece before storing it for a friend.
		bool EngineCanStore(RE::TESObjectREFR& a_ref)
		{
			static REL::Relocation<CanStoreFn> canStore{ CAN_STORE_REF };
			return canStore(a_ref);
		}

		// The engine's own "may this be picked up" test, Workshop::WorkshopCanSelectRef (the function itself, not the patched
		// calls of it, and so there whether or not the picks are hooked): what the host's game asks of its piece before moving
		// it for a friend. It looks the reference's base up in workshop mode's list of bases that are only ever scrapped, and
		// reads nothing of workshop mode's own state (no current workbench): asked outside workshop mode as it is inside.
		bool EngineCanSelect(RE::TESObjectREFR& a_ref)
		{
			static REL::Relocation<CanSelectFn> canSelect{ WORKSHOP_CAN_SELECT_REF };
			return canSelect(a_ref);
		}

		// The Scrap hint on a copy: shown when the host allows a friend's scrap, by the engine's own test, as for any piece
		// (a copy's base is its builder's: a piece a recipe makes passes); hidden when the host's setting is off, and on a
		// copy of the host's wire (the host's game doesn't scrap a wire for a friend: ScrapKeyHook says so when pressed).
		bool CanScrapHook(RE::TESObjectREFR& a_ref, bool a_flag)
		{
			if (AdmitsCopy(a_ref)) {
				if (!EditAllowed()) {
					return false;
				}
				if (IsWire(a_ref.GetObjectReference())) {
					return true;  // (as the store hint)
				}
			}
			return originalCanScrap(a_ref, a_flag);
		}

		// The button bar's test alone (CanSelectPlacementRef's one caller is the bar's update, which passes this and the
		// engine's "needs repair" as two flags). On a copy: a wrecked one passes while friends may edit, as a wrecked piece
		// of the player's own does, so the bar offers Repair on it (the Accept asks the host: SelectKeyHook). Any other copy's
		// move hint is hidden, unless copies may be picked up here (wsmode grab on), the host allows a friend's edits and it
		// is no wire; then the engine's own test, as for any piece (the key itself decides the rest).
		bool CanSelectHook(RE::TESObjectREFR& a_ref)
		{
			if (AdmitsCopy(a_ref)) {
				if (NeedsRepair(a_ref)) {
					return EditAllowed() && originalCanSelect(a_ref);
				}
				if (!grabsCopies.load() || !EditAllowed() || IsWire(a_ref.GetObjectReference())) {
					return false;
				}
			}
			return originalCanSelect(a_ref);
		}

		// A key on a copy, refused: counted, the first few logged, and (a_say) said on the HUD (one press, one notice).
		void RefusedKey(std::atomic<std::uint32_t>& a_counter, const char* a_what, const RE::TESObjectREFR& a_ref, bool a_say)
		{
			if (a_counter.fetch_add(1) < 3) {
				REX::INFO("WorkshopSync: workshop mode's {} of copy {:08X} refused: the host's piece", a_what, a_ref.GetFormID());
			}
			if (a_say) {
				Hud::Notify(Text::Get("workshop.shared.no_grab"));
			}
		}

		// The watched piece's bodies (each collision object under its 3D: the body id, its layer, whether it is in the cell's
		// havok world), for matching against a pick's cast.
		struct Bodies
		{
			std::vector<std::uint32_t> ids;
			std::string                text;
		};

		Bodies BodiesOf(RE::TESObjectREFR& a_ref, RE::NiAVObject* a_root)
		{
			const auto                   refCell = a_ref.GetParentCell();
			const auto                   world = refCell ? refCell->GetbhkWorld() : nullptr;
			Bodies                       out;
			std::vector<RE::NiAVObject*> stack{ a_root };
			std::size_t                  walked = 0;
			while (!stack.empty() && walked++ < 4096) {
				const auto node = stack.back();
				stack.pop_back();
				const auto object = node->collisionObject.get();
				if (const auto collision = object ? object->IsbhkNPCollisionObject() : nullptr) {
					RE::hknpBodyId id{};
					collision->GetBodyId(id);
					std::uint32_t raw = 0;
					std::memcpy(&raw, &id, sizeof(raw));
					const auto body = collision->GetBody();
					const auto layer = body ? (body->m_collisionFilterInfo & 0x7F) : 0xFFu;
					const bool added = world && raw != 0x7FFFFFFF && world->IsBodyAdded(id);
					out.ids.push_back(raw);
					if (out.ids.size() <= 6) {
						out.text += std::format("{}b{}:L{}{}", out.text.empty() ? "" : ",", raw, layer, added ? "" : "(not in world)");
					}
				}
				if (const auto parent = node->IsNode()) {
					for (const auto& child : parent->children) {
						if (child.get()) {
							stack.push_back(child.get());
						}
					}
				}
			}
			return out;
		}

		// Whether the run's cast hit one of these bodies at all, its reference or not.
		bool InCast(const PickRun& a_run, const Bodies& a_bodies)
		{
			const auto kept = (std::min)(static_cast<std::size_t>((std::max)(a_run.castCount, 0)), a_run.cast.size());
			for (std::size_t i = 0; i < kept; ++i) {
				if (std::ranges::find(a_bodies.ids, a_run.cast[i].body) != a_bodies.ids.end()) {
					return true;
				}
			}
			return false;
		}

		// Where a point stands from the run's ray: how far along it, and how far off it.
		std::pair<float, float> AlongAndMiss(const PickRun& a_run, const RE::NiPoint3& a_point)
		{
			const auto  to = RE::NiPoint3{ a_point.x - a_run.from.x, a_point.y - a_run.from.y, a_point.z - a_run.from.z };
			const float length = std::sqrt(a_run.dir.x * a_run.dir.x + a_run.dir.y * a_run.dir.y + a_run.dir.z * a_run.dir.z);
			const auto  unit = length > 0.0f ? RE::NiPoint3{ a_run.dir.x / length, a_run.dir.y / length, a_run.dir.z / length } : RE::NiPoint3{};
			const float along = to.x * unit.x + to.y * unit.y + to.z * unit.z;
			const auto  off = RE::NiPoint3{ to.x - along * unit.x, to.y - along * unit.y, to.z - along * unit.z };
			return { along, std::sqrt(off.x * off.x + off.y * off.y + off.z * off.z) };
		}

		// Whether the run's search reached the reference (its hits as the search met them).
		bool SearchReached(const PickRun& a_run, std::uint32_t a_ref)
		{
			const auto kept = (std::min)(a_run.count, static_cast<std::uint32_t>(a_run.hits.size()));
			for (std::uint32_t i = 0; i < kept; ++i) {
				if (a_run.hits[i].ref == a_ref) {
					return true;
				}
			}
			return false;
		}
	}

	void InstallPicks()
	{
		if (picksInstalled) {
			return;
		}
		struct Site
		{
			REL::ID       function;
			std::size_t   offset;
			REL::ID       target;
			void*         hook;
			void**        original;  // where the call's own target goes (the first site of each hook)
			const char*   what;
		};
		const auto at = [](auto& a_original) { return reinterpret_cast<void**>(&a_original); };
		const std::array<Site, 11> sites{ {
			{ PICK_GENERAL, PICK_BLOCKED_CALL, IS_INTERACTION_BLOCKED, reinterpret_cast<void*>(&PickBlockedHook), at(originalIsBlocked), "the general pick's test" },
			{ PICK_WIRE, PICK_BLOCKED_CALL, IS_INTERACTION_BLOCKED, reinterpret_cast<void*>(&PickBlockedHook), at(originalIsBlocked), "the wire pick's test" },
			{ CAN_STORE_PLACEMENT_ITEM, CAN_STORE_CALL, CAN_STORE_REF, reinterpret_cast<void*>(&CanStoreHook), at(originalCanStore), "the store test" },
			{ REQUEST_STORE_PLACEMENT_ITEM, REQUEST_STORE_CALL, CAN_STORE_REF, reinterpret_cast<void*>(&CanStoreHook), at(originalCanStore), "the store request's test" },
			{ CAN_SCRAP_PLACEMENT_REF, CAN_SCRAP_CALL, CAN_SCRAP_REF, reinterpret_cast<void*>(&CanScrapHook), at(originalCanScrap), "the scrap button" },
			{ REQUEST_SCRAP_PLACEMENT_ITEM, REQUEST_SCRAP_CALL, CAN_SCRAP_REF, reinterpret_cast<void*>(&ScrapKeyHook), at(originalCanScrap), "the scrap key" },
			{ CAN_SELECT_PLACEMENT_REF, CAN_SELECT_CALL, WORKSHOP_CAN_SELECT_REF, reinterpret_cast<void*>(&CanSelectHook), at(originalCanSelect), "the move button" },
			{ WORKSHOP_MENU_EVENT, MENU_SELECT_CALL, WORKSHOP_CAN_SELECT_REF, reinterpret_cast<void*>(&SelectKeyHook), at(originalCanSelect), "the menu's Accept (the grab)" },
			{ WORKSHOP_MENU_EVENT, MENU_STORE_CALL, CAN_STORE_PLACEMENT_ITEM, reinterpret_cast<void*>(&StoreKeyHook), at(originalCanStoreItem), "the menu's Store key" },
			{ SCRAP_ACCEPT, SCRAP_ACCEPT_CALL, SCRAP_REFERENCE, reinterpret_cast<void*>(&ScrapAcceptHook), at(originalScrapReference), "the scrap confirmation's Yes" },
			{ STORE_ACCEPT, STORE_ACCEPT_CALL, DESTROY_ITEM, reinterpret_cast<void*>(&StoreAcceptHook), at(originalDestroyItem), "the store box's Yes" },
		} };
		// Every site as 1.11.240 has it (a call to the function the plugin expects), or none is patched: the hooks only make
		// sense together (a copy picked but not refused at the gates could be scrapped for free).
		// A site may hold another plugin's hook of the call instead (ours then goes in front of it and calls it). Sites that
		// keep one original between them must reach the same function, or that original would be wrong for one of them.
		std::array<HookChain::Found, 11> found{};
		for (std::size_t i = 0; i < sites.size(); ++i) {
			const auto& site = sites[i];
			found[i] = HookChain::AtCall(HookChain::Site(site.function.id(), site.offset, site.target.address()), site.target.address());
			bool shared = true;
			for (std::size_t j = 0; j < i; ++j) {
				shared = shared && (sites[j].original != site.original || found[j].function == found[i].function);
			}
			if (!found[i].Chains() || !shared) {
				REX::WARN("WorkshopSync: {} ({:X}+{:X}) doesn't call what 1.11.240 calls there (another plugin's patch?); the shared workshop's picks are not patched, so the host's pieces can't be wired by friends",
					site.what, site.function.address(), site.offset);
				return;
			}
		}
		// The picks' own calls: each pick's run (the pick watch's ray) and its cast's sorted hits (the watch's view of the whole
		// cast), each hit's reference in both picks (a friend's stand-in named the player: passed by), the general filter, which
		// admits the copies the test above admitted, and the wire filter (watched: its verdicts and the wire's target). Each
		// patched only if 1.11.240's call is there: without them the picks still work, unwatched, a stand-in in front hides what
		// is behind it, and a copy the general filter refuses stays unpicked.
		const std::array<Site, 8> watch{ {
			{ FOREGROUND_JOB, FOREGROUND_PICK_CALL, PICK_GENERAL, reinterpret_cast<void*>(&GeneralPickHook), at(originalGeneralPick), "the general pick's run" },
			{ PICK_GENERAL, PICK_SORT_CALL, PICK_SORT, reinterpret_cast<void*>(&PickSortHook), at(originalPickSort), "the general pick's cast" },
			{ PICK_GENERAL, PICK_HIT_CALL, FIND_BODY_REF, reinterpret_cast<void*>(&PickHitHook), at(originalFindBodyRef), "the general pick's hits" },
			{ PICK_WIRE, PICK_HIT_CALL, FIND_BODY_REF, reinterpret_cast<void*>(&PickHitHook), at(originalFindBodyRef), "the wire pick's hits" },
			{ PICK_GENERAL, PICK_FILTER_CALL, GENERAL_FILTER, reinterpret_cast<void*>(&PickFilterHook), at(originalGeneralFilter), "the general pick's filter" },
			{ FOREGROUND_JOB, FOREGROUND_WIRE_CALL, PICK_WIRE, reinterpret_cast<void*>(&WirePickHook), at(originalWirePick), "the wire pick's run" },
			{ PICK_WIRE, PICK_SORT_CALL, PICK_SORT, reinterpret_cast<void*>(&PickSortHook), at(originalPickSort), "the wire pick's cast" },
			{ PICK_WIRE, PICK_FILTER_CALL, WIRE_FILTER, reinterpret_cast<void*>(&WireFilterHook), at(originalWireFilter), "the wire filter" },
		} };
		// Each the game's call or another plugin's hook of it. The sites that keep one original between them (both casts, both
		// hits) go in only where they reach the same function (HookChain::Pick, the game's where either still calls it).
		std::array<HookChain::Found, 8> watchFound{};
		for (std::size_t i = 0; i < watch.size(); ++i) {
			watchFound[i] = HookChain::AtCall(HookChain::Site(watch[i].function.id(), watch[i].offset, watch[i].target.address()), watch[i].target.address());
		}
		std::array<bool, 8> watchable{};
		for (std::size_t i = 0; i < watch.size(); ++i) {
			const auto&                   site = watch[i];
			std::vector<HookChain::Found> group;
			for (std::size_t j = 0; j < watch.size(); ++j) {
				if (watch[j].original == site.original) {
					group.push_back(watchFound[j]);
				}
			}
			watchable[i] = HookChain::Joins(watchFound[i], HookChain::Pick(group, site.target.address()));
			if (!watchable[i]) {
				REX::WARN("WorkshopSync: {} ({:X}+{:X}) doesn't call what 1.11.240 calls there (another plugin's patch?); not watched", site.what, site.function.address(), site.offset);
			}
		}
		// One call stub per distinct hook: nine, and the watch's six (both picks' casts share one, and both picks' hits).
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < 15 * CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the shared workshop's hooks ({} bytes free); the host's pieces can't be wired by friends", trampoline.free_size());
			return;
		}
		for (std::size_t i = 0; i < sites.size(); ++i) {
			const auto& site = sites[i];
			HookChain::Note(found[i], std::format("WorkshopSync: {}", site.what));
			const auto original = trampoline.write_call<5>(HookChain::Site(site.function.id(), site.offset, site.target.address()), site.hook);
			if (!*site.original) {
				*site.original = reinterpret_cast<void*>(original);
			}
		}
		std::size_t watched = 0;
		for (std::size_t i = 0; i < watch.size(); ++i) {
			if (watchable[i]) {
				HookChain::Note(watchFound[i], std::format("WorkshopSync: {}", watch[i].what));
				const auto original = trampoline.write_call<5>(HookChain::Site(watch[i].function.id(), watch[i].offset, watch[i].target.address()), watch[i].hook);
				if (!*watch[i].original) {
					*watch[i].original = reinterpret_cast<void*>(original);
				}
				++watched;
			}
		}
		picksInstalled = true;
		REX::INFO("WorkshopSync: workshop mode's picks hooked ({} sites, and {} of the picks' own calls): at a settlement the host owns, a friend can highlight and wire the host's pieces, never grab them, and their scrap or store of one is asked of the host",
			sites.size(), watched);
	}

	std::string PickForDev(std::optional<RE::TESObjectREFR*> a_watch)
	{
		// The piece described below: the one watched now, or with "off" the one that was (the last runs are of it).
		auto watched = pickWatch.load();
		if (a_watch) {
			const auto was = pickWatch.exchange(*a_watch ? (*a_watch)->GetFormID() : 0);
			watched = *a_watch ? (*a_watch)->GetFormID() : was;
		}
		PickRun run;
		PickRun wire;
		{
			std::scoped_lock l{ pickLock };
			run = generalPick.last;
			wire = wirePick.last;
		}
		const auto now = std::chrono::steady_clock::now();
		auto       out = std::format("pick watch={:08X} runs={} copyHits={} copyRefused={} picksAdmitted={} filterAdmitted={} filterOtherBench={} standInsPassed={} openBench={:08X}",
				  pickWatch.load(), pickRuns.load(), pickCopyHits.load(), pickCopyRefused.load(), picksAdmitted.load(), filterAdmitted.load(), filterOtherBench.load(), standInsPassed.load(),
				  OpenBench());
		const bool ran = run.at != std::chrono::steady_clock::time_point{};
		if (ran) {
			const auto ago = std::chrono::duration_cast<std::chrono::milliseconds>(now - run.at).count();
			out += std::format(" | last run {} ms ago: ray from ({:.0f}, {:.0f}, {:.0f}) along ({:.3f}, {:.3f}, {:.3f}) cell={:08X}; {}; picked={:08X}; {}", ago, run.from.x, run.from.y,
				run.from.z, run.dir.x, run.dir.y, run.dir.z, run.cell, DescribeHits(run), run.picked, DescribeCast(run));
		} else {
			out += " | no run yet (workshop mode not up, idle and unhooked?)";
		}
		// The wire pick's last run (it runs each frame the placement item is a wire): picked is the wire's target.
		const bool wireRan = wire.at != std::chrono::steady_clock::time_point{};
		out += std::format(" | wire pick runs={} targets={} copyYes={} copyNo={}", wirePickRuns.load(), wireTargets.load(), wireFilterCopyYes.load(), wireFilterCopyNo.load());
		if (wireRan) {
			const auto ago = std::chrono::duration_cast<std::chrono::milliseconds>(now - wire.at).count();
			out += std::format(": wire run {} ms ago: ray from ({:.0f}, {:.0f}, {:.0f}) along ({:.3f}, {:.3f}, {:.3f}); {}; target={:08X}; {}", ago, wire.from.x, wire.from.y, wire.from.z,
				wire.dir.x, wire.dir.y, wire.dir.z, DescribeHits(wire), wire.picked, DescribeCast(wire));
		}
		// Where the watched piece stands from each ray: how far along it, how far off it (its bound's center), against its radius.
		const auto ref = watched ? SaveGuard::LookUp<RE::TESObjectREFR>(watched) : nullptr;
		const auto root = ref ? ref->Get3D() : nullptr;
		if (!root) {
			return watched ? out + std::format(" | {:08X}: no 3D", watched) : out;
		}
		const auto bodies = BodiesOf(*ref, root);
		const auto center = root->worldBound.center;
		const auto cell = ref->GetParentCell();
		if (ran) {
			const auto [along, miss] = AlongAndMiss(run, center);
			out += std::format(" | {:08X}: bodies {} [{}] inCast={}", watched, bodies.ids.size(), bodies.ids.empty() ? "none: no collision" : bodies.text, InCast(run, bodies));
			out += std::format(" | {:08X}: center ({:.0f}, {:.0f}, {:.0f}) radius={:.0f} along={:.0f} miss={:.0f} cell={:08X} copy={} blocked={} hit={}", watched, center.x, center.y, center.z,
				root->worldBound.fRadius, along, miss, cell ? cell->GetFormID() : 0, IsCopy(ref), Blocked(*ref), SearchReached(run, watched));
		}
		if (wireRan) {
			const auto [along, miss] = AlongAndMiss(wire, center);
			out += std::format(" | wire {:08X}: radius={:.0f} along={:.0f} miss={:.0f} inCast={} reached={} target={}", watched, root->worldBound.fRadius, along, miss, InCast(wire, bodies),
				SearchReached(wire, watched), wire.picked == watched);
		}
		return out;
	}
}
