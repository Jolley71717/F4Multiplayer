#include "game/WorkshopParts.h"

#include "Config.h"
#include "Text.h"
#include "game/Companions.h"
#include "game/Equipment.h"
#include "game/HookChain.h"
#include "game/HostRules.h"
#include "game/Hud.h"
#include "game/LinkedTargets.h"
#include "game/NpcNaming.h"
#include "game/NpcSync.h"
#include "game/PutAwayCount.h"
#include "game/Puppets.h"
#include "game/QuestActors.h"
#include "game/SaveGuard.h"
#include "game/SettlerSpawns.h"
#include "game/Spawns.h"
#include "game/StageRules.h"
#include "game/WorkshopSync.h"
#include "MainThread.h"
#include "Runtime.h"

// WorkshopSync's part for what a friend's game puts away: our own pieces and our own settlers, robots and turrets at the
// settlements another player's game runs are out of sight for the session, and untouched in our save (PutAway.h).
// What it shares with the rest is in WorkshopParts.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// A friend's own pieces at the host's settlements, put away for the session (PutAway.h), and the ones of ours that were
		// kept as our own in this session (the host was away): they stand.
		PutAway::Away             putAway;
		std::map<std::uint32_t, SharedWorkshop::KeptAs> keptOwnPieces;  // ...with how each stood when it was kept (KeptStateOf)
		bool                      putAwayNoted = false;  // the HUD note on the first put-away of the session was shown
		Clock::time_point         nextPutAway{};
		std::uint64_t             putAwayShown = 0;  // pieces shown again (leaving, a workbench the host lost)
		std::uint64_t             putAwayDone = 0;   // calls to cull and switch a piece's collision off

		// ...and our own settlers made at run time there (PutAway::Settlers): disabled for the session, each with its handle. The
		// lock guards both: a save's work, a cell's detach event and a script's Disable may come off the main thread. Never held
		// while the engine is called to disable or enable one.
		PutAway::Settlers                                      settlersAway;
		std::unordered_map<std::uint32_t, RE::ObjectRefHandle> settlersAwayHandles;
		std::mutex                                             settlersAwayLock;
		Clock::time_point                                      nextSettlersAway{};
		bool                                                   settlersAwayReady = false;  // the Disable hook and the detach sink are in (InstallSettlersAway)
		bool                                                   settlersLandingPosted = false;  // SettlersLandingCheck is posted (the lock)
		std::uint64_t settlersPutAway = 0, settlersAgain = 0, settlersShownAgain = 0, settlersWaits = 0, settlersSaved = 0;
		std::uint64_t settlersGameDisabled = 0, settlersLeftGames = 0, settlersDetached = 0, settlersGuarded = 0;
		std::unordered_set<std::uint32_t> settlersTemporarySeen;  // ours there but temporary references: left standing (logged once each)
		std::unordered_set<std::uint32_t> settlersDroppedSeen;    // ...with dropped items a disable would delete (the same)
		std::unordered_set<std::uint32_t> settlersSwitchesSeen;   // ...with others switched on and off with them (the same)
		PutAway::Holds                    settlersHolds;          // our own hold on each, so none turns temporary. Main thread
		std::unordered_map<std::uint32_t, std::pair<RE::ObjectRefHandle, std::uint32_t>> settlersHeldRefs;  // ...its reference and the owner's id. Main thread
		std::uint64_t                     settlersRefused = 0;    // left standing: the engine didn't keep them for us
		PutAway::RobotsBefore             robotsBefore;           // our robots there from before the session. Main thread
		std::uint64_t                     robotsPutAway = 0, turretsPutAway = 0, animalsPutAway = 0;  // of settlersPutAway
		PutAwayCount::Due                 settlersRecounts;        // workbenches to recount once what we did there has landed. Main thread
		bool                              settlersRecountPosted = false;  // SettlersRecountCheck is posted. Main thread
		std::uint64_t                     settlersRecounted = 0;   // recounts asked for so
		std::atomic<std::uint64_t>        settlersCounted{ 0 };    // times one put away was added to a recount (any thread)
		std::unordered_map<std::uint32_t, Clock::time_point> settlersGameDisabling;  // the game's Disable calls lately (the lock)

		// ---- A friend's own pieces at the host's settlements, put away for the session (PutAway.h) ----
		//
		// In a friend's game under the shared workshop: each of the host's settlements (hostSettlements) that is loaded has its
		// list of workshop items read a few times a second; our own pieces from before the session in it (never a copy, never
		// one made or kept in the session, never an actor) are culled, and with bPutAwayWalkThrough their collision is switched
		// off too. Only those two things: a node's culled flag and a body's collision switch are not saved, so nothing is
		// disabled, moved, unlinked or deleted, and nothing needs undoing in a save. (Collision stays by default: a loose object
		// resting on a piece falls when it goes, and where it lands is saved, measured on the rig.) A 3D made anew (a cell loaded again) is told again; leaving the session,
		// a settlement the host loses and the switch turned off show them again.

		constexpr auto PUT_AWAY_EVERY = std::chrono::milliseconds(500);

		bool PutAwayActive()
		{
			return !hosting && PutAway::Active(Config::Get().putAwayOwnSettlements, HandsOver());
		}

		// The settlements whose pieces of ours are put away, ascending: the host's (a friend's game), and those another friend runs
		// (any game, the host's too).
		std::vector<std::uint32_t> PutAwayBenches()
		{
			std::vector<std::uint32_t> out;
			if (!Config::Get().putAwayOwnSettlements || !HostRules::InSession()) {
				return out;
			}
			{
				std::scoped_lock l{ runnersLock };
				out = runners.OfOthers(ourId);
			}
			if (PutAwayActive()) {
				for (const auto bench : hostSettlements.Owned()) {
					if (RunnerOf(bench) == 0) {
						out.push_back(bench);
					}
				}
				std::ranges::sort(out);
			}
			return out;
		}

		// Culled (again each time: a 3D that is loaded again comes back shown), and, when a_collision, its collision off.
		void PutAwayHide(RE::TESObjectREFR& a_ref, bool a_cull, bool a_collision)
		{
			if (const auto root = a_ref.Get3D()) {
				if (a_cull && !root->GetAppCulled()) {
					root->SetAppCulled(true);
				}
				if (a_collision) {
					RE::bhkWorld::EnableCollision(root, false, true, true);
				}
			}
		}

		// Shown, and solid again. a_root: the 3D we switched the collision of off; a 3D made since has its own collision.
		void PutAwayShow(RE::TESObjectREFR& a_ref, std::uintptr_t a_root, bool a_force)
		{
			if (const auto root = a_ref.Get3D()) {
				if (root->GetAppCulled()) {
					root->SetAppCulled(false);
				}
				if (a_root == reinterpret_cast<std::uintptr_t>(root) && (Config::Get().putAwayWalkThrough || a_force)) {
					RE::bhkWorld::EnableCollision(root, true, true, true);
				}
			}
		}

		void PutAwayShowThese(const std::vector<PutAway::Release>& a_these, const char* a_why)
		{
			for (const auto& one : a_these) {
				if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(one.ref) }; ref && !ref->IsDeleted()) {
					PutAwayShow(*ref, one.root);
				}
			}
			if (!a_these.empty()) {
				putAwayShown += a_these.size();
				REX::INFO("WorkshopSync: shown again, {} pieces of ours put away ({})", a_these.size(), a_why);
			}
		}

		void PutAwayShowAll(const char* a_why)
		{
			PutAwayShowThese(putAway.All(), a_why);
		}

		bool PutsAwayAt(std::uint32_t a_bench)
		{
			if (a_bench == 0 || !Config::Get().putAwayOwnSettlements || !HostRules::InSession()) {
				return false;
			}
			const auto runner = RunnerOf(a_bench);
			return runner != 0 ? runner != ourId : PutAwayActive() && hostSettlements.Owns(a_bench);
		}

		bool PutAwayPieceOf(RE::TESObjectREFR& a_ref, std::uint32_t a_bench);

		bool PutAwayEligibleHere(RE::TESObjectREFR& a_ref)
		{
			const auto bench = BenchOf(a_ref);
			const auto id = bench ? bench->GetFormID() : 0;
			return id != 0 && PutsAwayAt(id) && PutAwayPieceOf(a_ref, id);
		}

		// Whether a piece found in a host-owned workbench's list is one of ours to put away: built before the session, ours, standing
		// (whether it is put away is PutAwayCovered's too).
		bool PutAwayPieceOf(RE::TESObjectREFR& a_ref, std::uint32_t a_bench)
		{
			if (a_ref.As<RE::Actor>()) {
				return false;  // no actor is culled here: our runtime settlers, robots and turrets are SettlersAwayFrame's
			}
			const auto piece = PieceOf(a_ref);
			return piece.bench == a_bench && PutAway::Eligible({ .ref = piece.ref, .bench = piece.bench, .buildable = piece.buildable, .copy = piece.copy, .off = piece.off,
										 .madeNow = IsPendingPiece(piece.ref) || keptOwnPieces.contains(piece.ref) },
				true);
		}

		// Whether one of the pieces of whoever runs the settlement (our copy of it) of the same base, at the same workbench, stands at the piece's spot
		// (PutAway::COVER_TOLERANCE): only then does hiding ours leave no hole.
		bool PutAwayCovered(RE::TESObjectREFR& a_ref, std::uint32_t a_bench)
		{
			const auto tes = RE::TES::GetSingleton();
			if (!tes) {
				return false;
			}
			const PutAway::Spot        piece{ BaseIdOf(a_ref), a_bench, a_ref.data.location.x, a_ref.data.location.y, a_ref.data.location.z };
			const auto                 runner = RunnerOf(a_bench);
			std::vector<PutAway::Spot> stand;
			const RE::NiPoint3         at = a_ref.data.location;
			tes->ForEachReferenceInRange(at, PutAway::COVER_TOLERANCE * 2.0f, [&](RE::TESObjectREFR* a_other) {
				if (a_other && a_other != &a_ref && (a_other->GetFormID() >> 24) == 0xFF && !a_other->IsDisabled() && !a_other->IsDeleted() && IsCopy(a_other) &&
					!InGraveyard(a_other)) {
					// (a copy is linked to no workbench: the workbench its report named is kept beside it, and only the pieces of whoever runs it count)
					std::uint32_t bench = 0;
					{
						std::scoped_lock l{ copyIdsLock };
						bench = (runner != 0 ? CopyOfPlayers(a_other->GetFormID(), runner) : HostsCopy(a_other->GetFormID())) ? copyBenches.Of(a_other->GetFormID()) : 0;
					}
					stand.push_back({ BaseIdOf(*a_other), bench, a_other->data.location.x, a_other->data.location.y, a_other->data.location.z });
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return PutAway::Covered(piece, stand);
		}

		void PutAwayFrame(Clock::time_point a_now)
		{
			const auto hosted = PutAwayBenches();
			if (hosted.empty()) {
				if (putAway.Size() > 0) {
					PutAwayShowAll(Config::Get().putAwayOwnSettlements ? "nobody else's settlements any more" : "bPutAwayOwnSettlements is off");
				}
				return;
			}
			if (a_now < nextPutAway) {
				return;
			}
			nextPutAway = a_now + PUT_AWAY_EVERY;
			std::vector<std::uint32_t> looked;
			std::size_t                budget = PutAway::PER_FRAME;
			bool                       whole = true;
			putAway.Begin();
			for (const auto id : hosted) {
				const RE::NiPointer<RE::TESObjectREFR> bench{ SaveGuard::LookUp<RE::TESObjectREFR>(id) };
				if (!bench) {
					continue;
				}
				if (!IsWorkbenchAnchor(bench.get())) {
					continue;  // not a workbench to us: its pieces are not read
				}
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				std::vector<RE::NiPointer<RE::TESObjectREFR>> items;
				if (children) {
					for (const auto& child : children->linkedChildren) {
						if (child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD) {
							if (auto ref = child.REFR.get(); ref && !Protocol::IsShareableRef(ref->GetFormID())) {
								items.push_back(std::move(ref));
							}
						}
					}
				}
				// ...and the pieces our game made in the bench's own cell that are linked to it, listed or not (a piece linked by the
				// console, as the rig does, is not always in the list; a built one is: this only adds)
				if (const auto cell = bench->GetParentCell()) {
					std::vector<std::uint32_t> made;
					{
						const RE::BSAutoLock l{ cell->spinLock };
						for (const auto& ref : cell->references) {
							if (ref && (ref->GetFormID() >> 24) == 0xFF) {
								made.push_back(ref->GetFormID());
							}
						}
					}
					for (const auto made_id : made) {
						if (std::ranges::any_of(items, [&](const auto& a_item) { return a_item->GetFormID() == made_id; })) {
							continue;
						}
						if (auto ref = RE::NiPointer<RE::TESObjectREFR>{ SaveGuard::LookUp<RE::TESObjectREFR>(made_id) }) {
							items.push_back(std::move(ref));
						}
					}
				}
				looked.push_back(id);
				for (const auto& item : items) {
					if (!PutAwayPieceOf(*item, id) || !PutAwayCovered(*item, id)) {
						continue;
					}
					const auto root = item->Get3D();
					if (putAway.Want(item->GetFormID(), id, reinterpret_cast<std::uintptr_t>(root))) {
						++putAwayDone;
						if (!putAwayNoted) {
							putAwayNoted = true;
							Hud::Notify(Text::Get("workshop.putaway"));
						}
						PutAwayHide(*item, true, Config::Get().putAwayWalkThrough);
						if (--budget == 0) {
							whole = false;  // the rest next frame (what is told already costs nothing then)
							break;
						}
					} else if (root) {
						PutAwayHide(*item, true, false);
					}
				}
				if (!whole) {
					break;
				}
			}
			if (!whole) {
				nextPutAway = a_now;  // not a whole look: nothing is shown again on it either
				return;
			}
			PutAwayShowThese(putAway.End(looked, hosted), "no longer listed or no longer another player's");
			for (const auto& [bench, count] : putAway.Changed()) {
				REX::INFO("WorkshopSync: put away {} of our own pieces at workbench {:08X} while another player's settlement stands in the session", count, bench);
			}
		}

		// ---- Our own settlers made at run time at the host's settlements, put away for the session (PutAway::Settlers) ----
		//
		// In a friend's game while the pieces are put away (PutAwayActive): every settler our game made at run time and linked
		// to one of the host's settlements (a beacon's recruit of our own save, the Castle siege's Defenders our own run of it
		// made at its 10) is disabled, so the host's settlers (plugin NPCs mirrored, its runtime ones as settler spawns) are the
		// settlement's only ones here. Looked for twice a second in the workbench's linked children and among the actors in high
		// process linked there. Only a persistent reference in an attached cell is put away (PutAway::SettlerEligible), and it is
		// let go the moment either stops (SettlersGuardFrame, every frame; SettlersCellDetaching, at its cell's pre-detach event),
		// so it is always in memory, reachable by BeforeSave, while it is disabled by us: no save holds one we disabled. Shown
		// again (enabled) as the session ends, the host's game goes, the workbench stops being the host's or the switch goes off;
		// forgotten (not touched) when the world goes. Only our own disable is undone: a Disable of the game's on one we hold
		// (ActorDisableHook) makes it the game's.

		thread_local bool ourSettlerDisable = false;  // the Disable call under way is ours (DisableOurSettler), not the game's

		// The engine's side of PutAway::Holds: a reference kept persistent by our own word, its own base object as the owner (as
		// Equipment::HoldFrame), so our letting go never takes the game's own hold off. Main thread, settlersAwayLock not held.
		struct SettlerKeeper
		{
			RE::NiPointer<RE::TESObjectREFR> Ref(std::uint32_t a_ref) const
			{
				const auto it = settlersHeldRefs.find(a_ref);
				auto       ref = it != settlersHeldRefs.end() ? it->second.first.get() : RE::NiPointer<RE::TESObjectREFR>{};
				return ref && ref->GetFormID() == a_ref && !ref->IsDeleted() ? ref : RE::NiPointer<RE::TESObjectREFR>{};
			}
			bool Gone(std::uint32_t a_ref) const { return !Ref(a_ref); }
			bool Disabled(std::uint32_t a_ref) const
			{
				const auto ref = Ref(a_ref);
				return ref && ref->IsDisabled();
			}
			bool Persistent(std::uint32_t a_ref) const
			{
				const auto ref = Ref(a_ref);
				return ref && (ref->formFlags & PERSISTENT_FLAG) != 0;
			}
			void Hold(std::uint32_t a_ref) const
			{
				const auto ref = Ref(a_ref);
				const auto owner = ref ? RE::TESForm::GetFormByID(settlersHeldRefs.at(a_ref).second) : nullptr;
				if (const auto manager = RE::BGSDynamicPersistenceManager::GetSingleton(); manager && owner) {
					manager->PromoteReference(ref.get(), owner);
				}
			}
			void LetGo(std::uint32_t a_ref) const
			{
				const auto ref = Ref(a_ref);
				const auto owner = ref ? RE::TESForm::GetFormByID(settlersHeldRefs.at(a_ref).second) : nullptr;
				if (const auto manager = RE::BGSDynamicPersistenceManager::GetSingleton(); manager && owner) {
					manager->DemoteReference(ref.get(), owner, false);
				}
			}
		};

		// Before our first disable of one. False: the engine doesn't keep it, it is left standing.
		bool HoldOurSettler(RE::Actor& a_actor)
		{
			const auto id = a_actor.GetFormID();
			if (!settlersHolds.Has(id)) {  // (one still waiting to be let go of keeps the owner it was held with)
				const auto base = a_actor.GetObjectReference();
				settlersHeldRefs[id] = { a_actor.GetHandle(), base ? base->GetFormID() : 0 };
			}
			SettlerKeeper keeper;
			if (settlersHolds.Take(id, keeper)) {
				return true;
			}
			settlersHeldRefs.erase(id);
			return false;
		}

		// One let go of: our hold goes too, once it is enabled (a_games: the game's own disable, left as it is).
		void LetGoOfSettler(std::uint32_t a_id, bool a_games)
		{
			SettlerKeeper keeper;
			settlersHolds.Release(a_id, a_games, keeper);
			if (!settlersHolds.Has(a_id)) {
				settlersHeldRefs.erase(a_id);
			}
		}

		void DisableOurSettler(RE::Actor& a_actor)
		{
			ourSettlerDisable = true;
			a_actor.Disable();
			ourSettlerDisable = false;
		}

		void SettlersShowThese(const std::vector<PutAway::SettlerRelease>& a_these, const char* a_why);

		// ---- Those put away still count in our own world's figures (PutAwayCount.h) ----

		// The recount's count of the references linked to a workbench (+3A71D0): (the workbench's linked children, the
		// workbench, the workshop item keyword).
		using CountLinkedFn = void (*)(void*, RE::TESObjectREFR**, RE::BGSKeyword*);
		CountLinkedFn originalCountLinked = nullptr;

		struct AwayCounted
		{
			RE::NiPointer<RE::TESObjectREFR> ref;
			PutAwayCount::Facts              facts;
		};

		// Those of ours put away at the workbench, held, with their flags now. The lock is let go before the game is called.
		std::vector<AwayCounted> AwayToCount(std::uint32_t a_bench)
		{
			std::vector<AwayCounted> out;
			std::scoped_lock         l{ settlersAwayLock };
			for (const auto id : settlersAway.OursAt(a_bench)) {
				if (auto ref = SettlerFlags{}.Ref(id)) {
					const bool disabled = ref->IsDisabled();
					out.push_back({ std::move(ref), { .ours = true, .disabledBefore = disabled } });
				}
			}
			return out;
		}

		// On whichever thread recounts: a script's RecalculateResources comes on a script thread, the rest on the main one. It
		// does for each of ours what the game's count does for one it counts, and touches no flag.
		void CountLinkedHook(void* a_children, RE::TESObjectREFR** a_bench, RE::BGSKeyword* a_item)
		{
			const auto bench = a_bench ? *a_bench : nullptr;
			auto       away = bench && a_item ? AwayToCount(bench->GetFormID()) : std::vector<AwayCounted>{};
			originalCountLinked(a_children, a_bench, a_item);
			if (away.empty()) {
				return;
			}
			const auto data = RE::TESDataHandler::GetSingleton();
			if (!data) {
				return;
			}
			using asked_t = char (*)(RE::TESObjectREFR*);
			using add_t = std::uint64_t (*)(void**, RE::ActorValueInfo*);
			static REL::Relocation<asked_t> countsThere{ COUNTS_FOR_BENCH };
			static REL::Relocation<add_t>   addResource{ ADD_RESOURCE };
			for (auto& one : away) {
				one.facts.linked = LinkedTargets::Linked(*one.ref, a_item) == bench;
				one.facts.disabledAfter = one.ref->IsDisabled();
				one.facts.deleted = one.ref->IsDeleted();
				RE::TESObjectREFR* piece = one.ref.get();
				if (!PutAwayCount::Adds(one.facts) || countsThere(piece) == 0) {
					continue;
				}
				std::array<void*, 2> pair{ static_cast<void*>(&piece), static_cast<void*>(a_bench) };
				for (const auto value : data->GetFormArray<RE::ActorValueInfo>()) {
					if (value && PutAwayCount::CountsValue(static_cast<std::int32_t>(value->avType.underlying()), static_cast<std::uint32_t>(value->flags.underlying())) &&
						addResource(pair.data(), value) == 0) {
						break;
					}
				}
				settlersCounted.fetch_add(1, std::memory_order_relaxed);
			}
		}

		void RecountBench(RE::TESObjectREFR& a_bench);

		std::uint64_t SettlersNowMs()
		{
			return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
		}

		// Checked before every frame's game work, in a session or out of it, until none is due. Only a workbench whose cell is
		// attached: the game's own recount of a settlement that isn't loaded comes to 0. One left keeps its last figures.
		void SettlersRecountCheck()
		{
			settlersRecountPosted = false;
			for (const auto id : settlersRecounts.Take(SettlersNowMs())) {
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(id);
				if (IsWorkbenchAnchor(bench) && bench->parentCell && bench->parentCell->IsAttached()) {
					RecountBench(*bench);
					++settlersRecounted;
				}
			}
			if (!settlersRecounts.Empty()) {
				settlersRecountPosted = true;
				MainThread::Post(&SettlersRecountCheck);
			}
		}

		void SettlersAskRecount(std::uint32_t a_bench)
		{
			settlersRecounts.Ask(a_bench, SettlersNowMs());
			if (!settlersRecountPosted && !settlersRecounts.Empty()) {
				settlersRecountPosted = true;
				MainThread::Post(&SettlersRecountCheck);
			}
		}

		// One let go while our disable of it was still queued stays in the book until it lands (PutAway::Settlers::Landed):
		// checked before every frame's game work (MainThread::Post, in a session or out of it) until none is left. So is one whose
		// Enable has not landed: our hold on it goes then (PutAway::Holds::Check).
		void SettlersLandingCheck()
		{
			std::vector<PutAway::SettlerRelease> landed;
			{
				std::scoped_lock l{ settlersAwayLock };
				settlersLandingPosted = false;
				SettlerFlags flags;
				landed = settlersAway.Landed(flags);
			}
			if (settlersHolds.Waiting() != 0) {
				std::unordered_set<std::uint32_t> games;
				{
					std::scoped_lock l{ settlersAwayLock };
					for (const auto& [id, when] : settlersGameDisabling) {
						games.insert(id);
					}
				}
				SettlerKeeper keeper;
				settlersHolds.Check(keeper, [&](std::uint32_t a_ref) { return games.contains(a_ref); });
				std::erase_if(settlersHeldRefs, [](const auto& a_one) { return !settlersHolds.Has(a_one.first); });
			}
			SettlersShowThese(landed, "our disable landed after it was let go");
		}

		void SettlersWatchLanding()
		{
			{
				std::scoped_lock l{ settlersAwayLock };
				if (settlersLandingPosted || (settlersAway.Releasing() == 0 && settlersHolds.Waiting() == 0)) {
					return;
				}
				settlersLandingPosted = true;
			}
			MainThread::Post(&SettlersLandingCheck);
		}

		void SettlersShowThese(const std::vector<PutAway::SettlerRelease>& a_these, const char* a_why)
		{
			std::size_t shown = 0, leftGames = 0;
			for (const auto& one : a_these) {
				SettlersAskRecount(one.bench);
				RE::ObjectRefHandle handle;
				{
					std::scoped_lock l{ settlersAwayLock };
					if (const auto it = settlersAwayHandles.find(one.ref); it != settlersAwayHandles.end()) {
						handle = it->second;
						settlersAwayHandles.erase(it);
					}
				}
				const auto ref = handle.get();
				if (!ref || ref->GetFormID() != one.ref || ref->IsDeleted()) {
					LetGoOfSettler(one.ref, false);  // gone: only forgotten
					continue;
				}
				if (one.flagCleared) {
					// Cleared by hand for a save or its cell's detach: set back, so the engine's Enable sees it disabled (or, the
					// game's disable since, so it stays as the game left it).
					std::atomic_ref<std::uint32_t>{ ref->formFlags }.fetch_or(DISABLED_FLAG);
				}
				if (!one.enable) {
					++leftGames;  // the game's own disable since ours: never ours to switch on
					LetGoOfSettler(one.ref, true);
					continue;
				}
				if (ref->IsDisabled()) {
					ref->Enable(false);
					++shown;
				}
				LetGoOfSettler(one.ref, false);
			}
			if (!a_these.empty()) {
				settlersShownAgain += shown;
				settlersLeftGames += leftGames;
				REX::INFO("WorkshopSync: {} of our own settlers put away at the host's settlements are let go ({}; {} shown again, {} left as the game's own disable left them)",
					a_these.size(), a_why, shown, leftGames);
			}
			SettlersWatchLanding();  // any let go with our disable still queued: enabled once it lands
		}

		void SettlersShowAll(const char* a_why)
		{
			std::vector<PutAway::SettlerRelease> all;
			{
				std::scoped_lock l{ settlersAwayLock };
				all = settlersAway.All();
			}
			SettlersShowThese(all, a_why);
		}

		// The world they stood in is gone: what our book names is the old world's, and the loaded save holds them standing.
		void SettlersForgetWorld()
		{
			std::scoped_lock l{ settlersAwayLock };
			settlersAway.Forget();
			settlersAwayHandles.clear();
			settlersTemporarySeen.clear();
			settlersDroppedSeen.clear();
			settlersSwitchesSeen.clear();
			robotsBefore.Loaded();
			settlersRecounts.Clear();
			settlersGameDisabling.clear();
			settlersHolds.Forget();
			settlersHeldRefs.clear();
		}

		// The game (a script, the console, the engine) called Disable on an actor: one we hold is the game's from then on.
		// The game's Disable calls on our runtime actors lately, held or not (Judge's a_gameDisabling): its disable is queued, the
		// flag comes on a moment later. A note goes when a look sees the flag on, or ages out.
		constexpr auto        GAME_DISABLING_FOR = std::chrono::seconds(10);
		constexpr std::size_t GAME_DISABLING_MAX = 1024;

		void SettlerGameDisabled(std::uint32_t a_id)
		{
			if (!Protocol::IsSpawnRef(a_id)) {
				return;
			}
			const auto    now = Clock::now();
			bool          held = false;
			std::uint64_t count = 0;
			{
				std::scoped_lock l{ settlersAwayLock };
				if (settlersGameDisabling.size() >= GAME_DISABLING_MAX) {
					std::erase_if(settlersGameDisabling, [&](const auto& a_note) { return now - a_note.second >= GAME_DISABLING_FOR; });
				}
				if (settlersGameDisabling.size() < GAME_DISABLING_MAX || settlersGameDisabling.contains(a_id)) {
					settlersGameDisabling[a_id] = now;
				}
				held = settlersAway.GameDisabled(a_id);
				if (held) {
					count = ++settlersGameDisabled;
				}
			}
			if (held && count <= 16) {
				REX::INFO("WorkshopSync: our settler {:08X}, put away, was disabled by its own game too: the disable is the game's now, and it is not shown again by us", a_id);
			}
		}

		// A cell is about to detach (CellAttachDetachEvent, kPreDetach), before it can unload: those we hold in it are saved
		// standing from here on, whatever the engine keeps of them, and the frame's guard lets them go.
		void SettlersCellDetaching(const RE::TESObjectCELL* a_cell)
		{
			std::scoped_lock l{ settlersAwayLock };
			if (settlersAway.Size() == 0) {
				return;
			}
			std::vector<std::uint32_t> inCell;
			for (const auto& [id, handle] : settlersAwayHandles) {
				const auto ref = handle.get();
				if (ref && ref->parentCell == a_cell) {
					inCell.push_back(id);
				}
			}
			if (inCell.empty()) {
				return;
			}
			SettlerFlags flags;
			const auto   cleared = settlersAway.Detaching(inCell, flags);
			settlersDetached += inCell.size();
			REX::INFO("WorkshopSync: cell {:08X} detaches with {} of our own settlers put away in it ({} with their flag cleared now): let go", a_cell ? a_cell->GetFormID() : 0,
				inCell.size(), cleared);
		}

		class SettlersCellSink :
			public RE::BSTEventSink<RE::CellAttachDetachEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::CellAttachDetachEvent& a_event, RE::BSTEventSource<RE::CellAttachDetachEvent>*) override
			{
				if (a_event.cell && a_event.type == RE::CellAttachDetachEvent::EVENT_TYPE::kPreDetach) {
					SettlersCellDetaching(a_event.cell);
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		SettlersCellSink settlersCellSink;

		// A robot by its live race (a templated record's own race need not say so).
		bool IsRobot(const RE::Actor& a_actor)
		{
			const auto race = a_actor.race;
			return race && static_cast<const RE::BGSKeywordForm*>(race)->HasKeywordString("ActorTypeRobot");
		}

		// Whether it has followed our player. Yes when the faction can't be read: it is then left alone.
		bool WasCompanion(RE::Actor& a_actor)
		{
			const auto been = RE::TESForm::GetFormByID<RE::TESFaction>(StageRules::HAS_BEEN_COMPANION_FACTION);
			return !been || a_actor.IsInFaction(been);
		}

		bool OursPutAway(RE::Actor& a_actor)
		{
			{
				std::scoped_lock l{ settlersAwayLock };
				if (settlersAway.Has(a_actor.GetFormID())) {
					return true;
				}
			}
			return AwaitsPutAway(a_actor);
		}

		// One of a settlement's animals (SettlerSpawns::Animal), if it is linked to a workbench. For the host's sharing and a
		// friend's putting away alike.
		bool IsSettlementAnimal(const RE::Actor& a_actor)
		{
			const auto race = a_actor.race;
			if (!race || (static_cast<std::uint32_t>(race->data.flags) & QuestActors::RACE_ALLOWS_DIALOGUE) != 0) {
				return false;
			}
			SettlerSpawns::AnimalFacts facts{ .creature = true, .vertibird = race->GetFormID() == QuestActors::VERTIBIRD_RACE };
			facts.piece = IsRobot(a_actor) || IsRackBase(a_actor.GetObjectReference()) || IsTurretBase(BaseIdOf(a_actor));
			if (const auto links = a_actor.extraList ? a_actor.extraList->GetByType<RE::ExtraLinkedRef>() : nullptr) {
				for (const auto& link : links->linkedRefs) {
					const auto target = LinkedTargets::Target(link);
					const auto leader = target ? target->As<RE::Actor>() : nullptr;
					facts.led = facts.led || (leader && leader != &a_actor && !leader->IsDead(false) && !leader->IsDeleted());
				}
			}
			return SettlerSpawns::Animal(facts);
		}

		const char* KindName(const PutAway::SettlerFacts& a_facts) { return a_facts.turret ? "turret" : a_facts.robot ? "robot" : a_facts.animal ? "animal" : "settler"; }

		// The facts of one of our actors for PutAway::SettlerEligible, linked to a_bench. a_lookForCover: whether a turret's
		// cover is looked for, a walk over the references near it (never inside another such walk: TurretYields).
		PutAway::SettlerFacts SettlerAwayFacts(RE::Actor& a_actor, std::uint32_t a_bench, bool a_lookForCover)
		{
			PutAway::SettlerFacts facts;
			const auto            id = a_actor.GetFormID();
			facts.runtime = Protocol::IsSpawnRef(id);
			if (!facts.runtime) {
				return facts;
			}
			facts.theirs = Spawns::CopyIdOf(id) != 0 || Puppets::IsPuppet(&a_actor) || Puppets::IsRegistered(&a_actor) || PieceActor(a_actor) == BuiltWalk::ActorPiece::kCopy;
			facts.bench = a_bench;
			facts.hostOwns = PutsAwayAt(a_bench);
			facts.alive = !a_actor.IsDead(false) && !a_actor.IsDeleted();
			facts.companion = NpcSync::IsOurCompanion(&a_actor);
			const auto keyword = CommandKeyword();
			facts.commandable = keyword && static_cast<const RE::IKeywordFormBase&>(a_actor).HasKeyword(keyword);
			facts.rack = IsRackBase(a_actor.GetObjectReference());
			facts.robot = IsRobot(a_actor);
			if (facts.robot) {
				facts.wasCompanion = WasCompanion(a_actor);
				facts.madeNow = !robotsBefore.Has(a_bench, id, a_actor.GetHandle().get_handle());
			}
			facts.animal = IsSettlementAnimal(a_actor);
			facts.turret = !facts.robot && IsTurretBase(BaseIdOf(a_actor));
			if (facts.turret && facts.hostOwns) {
				facts.madeNow = IsPendingPiece(id) || keptOwnPieces.contains(id);
				facts.covered = a_lookForCover && PutAwayCovered(a_actor, a_bench);
				facts.powered = IsPowerPieceRef(a_actor) || TiedToPower(a_actor);
			}
			if (facts.robot || facts.turret) {
				std::scoped_lock l{ actorPiecesLock };
				facts.madeNow = facts.madeNow || actorPieces.contains(id);  // reported placed in this session
			}
			if (const auto extra = a_actor.extraList.get()) {
				facts.dropped = extra->HasType(RE::EXTRA_DATA_TYPE::kDroppedItemList);
				facts.switches = extra->HasType(RE::EXTRA_DATA_TYPE::kEnableStateChildren);
			}
			facts.persistent = (a_actor.formFlags & PERSISTENT_FLAG) != 0;
			facts.attached = a_actor.parentCell && a_actor.parentCell->IsAttached();
			{
				std::scoped_lock l{ settlersAwayLock };
				facts.stands = settlersAway.Stands(id);
			}
			return facts;
		}

		// Whether our player may see it now (PutAway::SettlerSeen), by its head's spot.
		bool SettlerInSight(RE::Actor& a_actor)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return true;
			}
			auto       at = a_actor.data.location;
			const auto distance = at.GetDistance(player->data.location);
			at.z += 100.0f;
			const auto screen = RE::HUDMenuUtils::WorldPtToScreenPt3(at);
			return PutAway::SettlerSeen(distance, screen.x, screen.y, screen.z);
		}

		// Every frame: one we hold is let go the moment it could be unloaded (no longer persistent, its cell not attached, its
		// cell detaching), so it is never out of BeforeSave's reach while disabled by us.
		void SettlersGuardFrame()
		{
			std::vector<PutAway::SettlerRelease> go;
			std::vector<std::uint32_t>           forced;  // in an attached cell, but no longer persistent though we hold it
			{
				std::scoped_lock l{ settlersAwayLock };
				if (settlersAway.Size() == 0) {
					return;
				}
				for (const auto id : settlersAway.Detached()) {
					if (auto one = settlersAway.Drop(id)) {
						go.push_back(*one);
					}
				}
				for (const auto id : settlersAway.Refs()) {
					const auto it = settlersAwayHandles.find(id);
					const auto ref = it != settlersAwayHandles.end() ? it->second.get() : RE::NiPointer<RE::TESObjectREFR>{};
					const bool exists = ref && ref->GetFormID() == id;
					const auto cell = exists ? ref->parentCell : nullptr;
					const auto keep = PutAway::Keep(exists, exists && ref->IsDeleted(), exists && (ref->formFlags & PERSISTENT_FLAG) != 0, cell && cell->IsAttached());
					if (keep == PutAway::SettlerKeep::kKeep) {
						continue;
					}
					if (keep == PutAway::SettlerKeep::kRelease && cell && cell->IsAttached() && settlersAway.LeaveStanding(id)) {
						forced.push_back(id);
					}
					if (auto one = settlersAway.Drop(id)) {
						go.push_back(*one);
					}
				}
			}
			settlersGuarded += go.size();
			for (const auto id : forced) {
				REX::WARN("WorkshopSync: our {:08X}, put away, is no longer persistent though we hold it: shown again, and left standing for the session", id);
			}
			SettlersShowThese(go, "its cell detaching or no longer attached, or no longer persistent: let go before it can be unloaded");  // (also when empty: one whose disable is still queued is watched till it lands)
		}

		bool WatchScriptDisables();  // below: a script's and the console's Disable, watched before their already-disabled check

		// Asked inside AtSpot's walk over the references at the spot, so it starts none of its own.
		bool TurretYields(RE::TESObjectREFR& a_ref)
		{
			const auto actor = a_ref.As<RE::Actor>();
			if (!actor || !settlersAwayReady) {
				return false;
			}
			const auto bench = BenchOf(a_ref);
			return bench && PutsAwayAt(bench->GetFormID()) && WatchScriptDisables() && PutAway::Yields(SettlerAwayFacts(*actor, bench->GetFormID(), false));
		}

		void SettlersAwayFrame(Clock::time_point a_now)
		{
			SettlersGuardFrame();
			const auto hosted = PutAwayBenches();
			if (hosted.empty() || !settlersAwayReady || !WatchScriptDisables()) {
				if (settlersAway.Size() > 0) {
					const char* why = !Config::Get().putAwayOwnSettlements ? "bPutAwayOwnSettlements is off" :
					                  hosted.empty()                       ? "nobody else's settlements any more" :
					                  !settlersAwayReady                   ? "Actor's Disable is not hooked" :
					                                                         "the script disable watch was lost";
					SettlersShowAll(why);
				}
				return;
			}
			if (a_now < nextSettlersAway) {
				return;
			}
			nextSettlersAway = a_now + PUT_AWAY_EVERY;
			// Our actors linked to each of those workbenches: the workbench's own list (loaded or not), and the actors in high
			// process (one linked by a script the list may miss).
			std::map<std::uint32_t, std::vector<RE::NiPointer<RE::TESObjectREFR>>> found;
			std::vector<std::uint32_t>                                            looked;
			for (const auto id : hosted) {
				const RE::NiPointer<RE::TESObjectREFR> bench{ SaveGuard::LookUp<RE::TESObjectREFR>(id) };
				if (!bench || !IsWorkbenchAnchor(bench.get())) {
					continue;
				}
				looked.push_back(id);
				auto&      list = found[id];
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				for (const auto& child : children->linkedChildren) {
					if (child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD) {
						if (auto ref = child.REFR.get(); ref && Protocol::IsSpawnRef(ref->GetFormID()) && ref->As<RE::Actor>()) {
							list.push_back(std::move(ref));
						}
					}
				}
			}
			if (const auto lists = RE::ProcessLists::GetSingleton()) {
				for (const auto& handle : lists->highActorHandles) {
					auto ptr = handle.get();
					const auto actor = ptr.get();
					if (!actor || !Protocol::IsSpawnRef(actor->GetFormID())) {
						continue;
					}
					const auto bench = BenchOf(*actor);
					const auto it = bench ? found.find(bench->GetFormID()) : found.end();
					if (it != found.end() && std::ranges::none_of(it->second, [&](const auto& a_ref) { return a_ref.get() == actor; })) {
						it->second.push_back(RE::NiPointer<RE::TESObjectREFR>{ actor });
					}
				}
			}
			for (const auto& [bench, refs] : found) {
				std::vector<PutAway::RobotsBefore::Seen> robots;
				for (const auto& ref : refs) {
					if (const auto actor = ref ? ref->As<RE::Actor>() : nullptr; actor && IsRobot(*actor)) {
						robots.push_back({ actor->GetFormID(), actor->GetHandle().get_handle() });
					}
				}
				robotsBefore.Look(bench, robots);
			}
			const auto    player = RE::PlayerCharacter::GetSingleton();
			std::uint32_t commanded = 0;
			if (player) {
				if (const auto actor = player->actorDoingPlayerCommand.get()) {
					commanded = actor->GetFormID();
				}
			}
			const auto talking = NpcSync::TalkingTo();
			{
				std::scoped_lock l{ settlersAwayLock };
				settlersAway.Begin();
			}
			for (const auto& [bench, refs] : found) {
				for (const auto& ref : refs) {
					const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
					const auto linked = actor ? BenchOf(*actor) : nullptr;
					if (!linked || linked->GetFormID() != bench) {
						continue;
					}
					const auto facts = SettlerAwayFacts(*actor, bench);
					const auto id = actor->GetFormID();
					if (!PutAway::SettlerEligible(facts)) {
						if (PutAway::SettlerOfHost(facts) && !facts.persistent && !facts.turret && settlersTemporarySeen.size() < 4096 && settlersTemporarySeen.insert(id).second &&
							settlersTemporarySeen.size() <= 16) {
							REX::INFO("WorkshopSync: our settler {:08X} at workbench {:08X} is a temporary reference: left standing (one its cell could unload while it is put away would be saved so)",
								id, bench);
						} else if (PutAway::SettlerOfHost(facts) && PutAway::Keepable(facts) && !PutAway::Harmless(facts)) {
							auto& seen = facts.dropped ? settlersDroppedSeen : settlersSwitchesSeen;
							if (seen.size() < 4096 && seen.insert(id).second && seen.size() <= 16) {
								REX::INFO("WorkshopSync: our {} {:08X} at workbench {:08X} is left standing: {}", KindName(facts), id, bench,
									facts.dropped ? "it dropped something, which a disable would delete from our world" : "other references are switched on and off with it");
							}
						}
						continue;
					}
					const bool       busy = PutAway::SettlerBusy((talking != 0 && talking == id) || commanded == id, actor->IsInCombat(), SettlerInSight(*actor));
					PutAway::SettlerDo what;
					{
						std::scoped_lock l{ settlersAwayLock };
						const bool disabled = actor->IsDisabled();
						bool       gameDisabling = false;
						if (const auto note = settlersGameDisabling.find(id); note != settlersGameDisabling.end()) {
							if (disabled || a_now - note->second >= GAME_DISABLING_FOR) {
								settlersGameDisabling.erase(note);  // landed (the flag is on), or aged out
							} else {
								gameDisabling = true;  // the game's disable is queued: not ours to claim
							}
						}
						what = settlersAway.Judge(id, bench, disabled, busy, gameDisabling);
						if (what == PutAway::SettlerDo::kPutAway || what == PutAway::SettlerDo::kAgain) {
							settlersAwayHandles[id] = actor->GetHandle();
						}
					}
					switch (what) {
					case PutAway::SettlerDo::kNone:
						break;
					case PutAway::SettlerDo::kWait:
						++settlersWaits;
						break;
					case PutAway::SettlerDo::kPutAway:
						if (!HoldOurSettler(*actor)) {
							{
								std::scoped_lock l{ settlersAwayLock };
								settlersAway.Refused(id);
								settlersAwayHandles.erase(id);
							}
							if (++settlersRefused <= 16) {
								REX::INFO("WorkshopSync: our {} {:08X} at workbench {:08X} is left standing for the session: the engine doesn't keep it persistent for us", KindName(facts), id, bench);
							}
							break;
						}
						DisableOurSettler(*actor);
						SettlersAskRecount(bench);
						robotsPutAway += facts.robot ? 1 : 0;
						turretsPutAway += facts.turret ? 1 : 0;
						animalsPutAway += facts.animal ? 1 : 0;
						if (++settlersPutAway <= 16) {
							REX::INFO("WorkshopSync: our {} {:08X} '{}' (base {:08X}) at workbench {:08X} is put away for the session: the host's settlement stands here, with the host's settlers",
								KindName(facts), id, NpcNaming::LogName(actor), BaseIdOf(*actor), bench);
						}
						break;
					case PutAway::SettlerDo::kAgain:
						DisableOurSettler(*actor);
						SettlersAskRecount(bench);
						if (++settlersAgain <= 16) {
							REX::INFO("WorkshopSync: our settler {:08X} at workbench {:08X}, put away, was enabled since (its own game's script, or our disable not landed): put away again", id,
								bench);
						}
						break;
					}
				}
			}
			std::vector<PutAway::SettlerRelease>                       ended;
			std::vector<std::pair<std::uint32_t, std::size_t>>         changed;
			{
				std::scoped_lock l{ settlersAwayLock };
				ended = settlersAway.End(looked, hosted);
				changed = settlersAway.Changed();
			}
			SettlersShowThese(ended, "no longer linked there, or no longer the host's");
			for (const auto& [bench, count] : changed) {
				REX::INFO("WorkshopSync: {} of our own settlers made at run time put away at workbench {:08X} while the host's settlement stands in the session", count, bench);
			}
		}

		// Actor's Disable (TESObjectREFR's virtual, slot 0xB0 of RE::VTABLE::Actor[0]): in 1.11.240 it is +C5D0D0 (2229661),
		// which returns at once on a disabled actor, else queues the disable (the flag is set a moment later by the queue's
		// own call of TESObjectREFR::Disable, a direct call that does not come back through this slot). A script's, the
		// console's and the engine's Disable of an NPC come through the slot. Read from the disassembly of 1.11.240, not run.
		constexpr REL::ID     ACTOR_VTABLE{ 1455516 };  // RE::VTABLE::Actor[0]
		constexpr std::size_t DISABLE_SLOT = 0xB0;
		constexpr REL::ID     ACTOR_DISABLE{ 2229661 };  // what the slot holds in 1.11.240

		using DisableFn = void (*)(RE::TESObjectREFR*);
		DisableFn originalActorDisable = nullptr;

		void ActorDisableHook(RE::TESObjectREFR* a_ref)
		{
			if (!ourSettlerDisable && a_ref) {
				SettlerGameDisabled(a_ref->GetFormID());
			}
			originalActorDisable(a_ref);
		}

		// A script's Disable and the console's never reach Actor's Disable on a reference that is disabled already: both read the
		// flag first and stop (seen on the rig: a put-away settler's script Disable was lost). So their entry points are watched
		// too, before that check: the Papyrus natives into the same flag-checking worker, ObjectReference.Disable, DisableNoWait
		// and DisableLinkChain (each native's object given its own copy of its vtable with MarshallAndDispatch, slot 0x16,
		// wrapped), and the console's and scripts' compiled `disable` (the command's execute function in the script functions'
		// table). Each notes the call on the reference it disables (SettlerGameDisabled; DisableLinkChain: each reference down the
		// chain its keyword names, as the worker walks it) and passes it on unchanged. Not watched: the debug console's
		// DisableAllActors. Checked again every 10 s: a plugin that binds one of the natives anew, or patches the command, after
		// our first look drops our wrapper, and the watch then fails closed (nothing put away from then on).
		constexpr std::size_t LINK_CHAIN_MOST = 256;       // references followed down a link chain at most
		constexpr auto        SCRIPT_WATCH_EVERY = std::chrono::seconds(10);

		enum ScriptDisableKind : std::size_t
		{
			kDisable,
			kDisableNoWait,
			kDisableLinkChain,
			kScriptDisableKinds
		};
		constexpr std::array<std::string_view, kScriptDisableKinds> SCRIPT_DISABLE_NAMES{ "Disable", "DisableNoWait", "DisableLinkChain" };

		std::array<ScriptDisableWatch, kScriptDisableKinds> scriptDisables;
		RE::SCRIPT_FUNCTION*                                disableCommand = nullptr;
		RE::SCRIPT_FUNCTION::ExecuteFunction_t*             originalDisableCommand = nullptr;
		bool                                                scriptDisablesWatched = false;
		bool                                                scriptDisablesTried = false;
		Clock::time_point                                   nextScriptWatchCheck{};

		bool SameName(const RE::BSFixedString& a_name, std::string_view a_want)
		{
			const auto name = a_name.c_str();
			return name && PutAway::SameNameAnyCase(name, a_want);  // the string pool may hold another case
		}

		// The form a Papyrus object variable stands for (its handle's object, of a_type), or none.
		void* ScriptForm(const RE::BSScript::Variable& a_var, std::uint32_t a_type)
		{
			if (!a_var.is<RE::BSScript::Object>()) {
				return nullptr;
			}
			const auto object = RE::BSScript::get<RE::BSScript::Object>(a_var);
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!object || !vm) {
				return nullptr;
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = object->GetHandle();
			return handles.IsHandleLoaded(handle) ? handles.GetObjectForHandle(a_type, handle) : nullptr;
		}

		template <std::size_t I>
		bool ScriptDisableHook(const RE::BSScript::NF_util::NativeFunctionBase* a_this, RE::BSScript::Variable& a_self, RE::BSScript::Internal::VirtualMachine& a_vm,
			std::uint32_t a_stackID, RE::BSScript::Variable& a_ret, const RE::BSScript::StackFrame& a_frame)
		{
			const auto self = static_cast<RE::TESObjectREFR*>(ScriptForm(a_self, RE::BSScript::GetVMTypeID<RE::TESObjectREFR>()));
			if constexpr (I == kDisableLinkChain) {
				// The references linked down the chain from self by the keyword (the first argument, None: the plain link).
				if (self) {
					RE::BGSKeyword* keyword = nullptr;
					if (a_frame.size > 0) {
						const auto& arg = a_frame.GetStackFrameVariable(0, a_frame.GetPageForFrame());
						keyword = static_cast<RE::BGSKeyword*>(ScriptForm(arg, RE::BSScript::GetVMTypeID<RE::BGSKeyword>()));
					}
					const auto chain = PutAway::LinkChainAfter(self, [&](RE::TESObjectREFR* a_ref) { return LinkedTargets::Linked(*a_ref, keyword); }, LINK_CHAIN_MOST);
					for (const auto ref : chain) {
						SettlerGameDisabled(ref->GetFormID());
					}
				}
			} else if (self) {
				SettlerGameDisabled(self->GetFormID());
			}
			return scriptDisables[I].original(a_this, a_self, a_vm, a_stackID, a_ret, a_frame);
		}

		constexpr std::array<MarshallFn, kScriptDisableKinds> SCRIPT_DISABLE_HOOKS{ &ScriptDisableHook<kDisable>, &ScriptDisableHook<kDisableNoWait>,
			&ScriptDisableHook<kDisableLinkChain> };

		bool DisableCommandHook(const RE::SCRIPT_PARAMETER* a_parameters, const char* a_compiledParams, RE::TESObjectREFR* a_refObject, RE::TESObjectREFR* a_container,
			RE::Script* a_script, RE::ScriptLocals* a_scriptLocals, float& a_returnValue, std::uint32_t& a_offset)
		{
			if (a_refObject) {
				SettlerGameDisabled(a_refObject->GetFormID());
			}
			return originalDisableCommand(a_parameters, a_compiledParams, a_refObject, a_container, a_script, a_scriptLocals, a_returnValue, a_offset);
		}

		// ObjectReference's script type, linked (its functions' table is only read once it is), or none.
		RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> LinkedReferenceType()
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type;
			if (!vm || !vm->GetScriptObjectType(RE::BSFixedString{ "ObjectReference" }, type) || !type || !type->IsLinked()) {
				return {};
			}
			return type;
		}

		// The type's native member function of that name (any case), or none.
		RE::BSScript::IFunction* NativeOf(RE::BSScript::ObjectTypeInfo& a_type, std::string_view a_name)
		{
			const auto funcs = a_type.GetMemberFuncIter();
			for (std::uint32_t i = 0; funcs && i < a_type.GetNumMemberFuncs(); ++i) {
				const auto function = funcs[i].func.get();
				if (function && function->GetIsNative() && SameName(function->GetName(), a_name)) {
					return function;
				}
			}
			return nullptr;
		}

		// Whether every wrapper is still in place: each native still the type's (not bound anew) and still on our vtable, and the
		// command still ours.
		bool ScriptWatchesInPlace()
		{
			const auto type = LinkedReferenceType();
			if (!type || !disableCommand || disableCommand->executeFunction != &DisableCommandHook) {
				return false;
			}
			for (std::size_t i = 0; i < kScriptDisableKinds; ++i) {
				const auto function = NativeOf(*type, SCRIPT_DISABLE_NAMES[i]);
				if (!function || function != scriptDisables[i].function ||
					std::atomic_ref<std::uintptr_t*>{ *reinterpret_cast<std::uintptr_t**>(function) }.load() != &scriptDisables[i].vtable[1]) {
					return false;
				}
			}
			return true;
		}

		// Main thread, once the game's scripts are loaded (the first look in a session): every entry point, or nothing put away;
		// checked again every 10 s, and given up (failing closed) once one is no longer ours.
		bool WatchScriptDisables()
		{
			if (scriptDisablesTried) {
				if (scriptDisablesWatched && Clock::now() >= nextScriptWatchCheck) {
					nextScriptWatchCheck = Clock::now() + SCRIPT_WATCH_EVERY;
					if (!ScriptWatchesInPlace()) {
						scriptDisablesWatched = false;
						REX::WARN("WorkshopSync: a script's Disable or the disable command is no longer watched (another plugin bound or patched it since); our own runtime settlers at the host's settlements are left standing from now on");
					}
				}
				return scriptDisablesWatched;
			}
			scriptDisablesTried = true;
			const auto type = LinkedReferenceType();
			const auto command = RE::SCRIPT_FUNCTION::LocateScriptCommand("Disable");
			if (!type || !command || !command->executeFunction) {
				REX::WARN("WorkshopSync: ObjectReference's script type (linked) or the disable command not found; our own runtime settlers at the host's settlements are left standing");
				return false;
			}
			// Every native found before any is touched.
			std::array<RE::BSScript::IFunction*, kScriptDisableKinds> natives{};
			for (std::size_t i = 0; i < kScriptDisableKinds; ++i) {
				natives[i] = NativeOf(*type, SCRIPT_DISABLE_NAMES[i]);
				if (!natives[i]) {
					REX::WARN("WorkshopSync: ObjectReference's native {} not found; our own runtime settlers at the host's settlements are left standing", SCRIPT_DISABLE_NAMES[i]);
					return false;
				}
			}
			for (std::size_t i = 0; i < kScriptDisableKinds; ++i) {
				auto&      watch = scriptDisables[i];
				auto&      vptrSlot = *reinterpret_cast<std::uintptr_t**>(natives[i]);
				const auto vptr = std::atomic_ref<std::uintptr_t*>{ vptrSlot }.load();
				watch.vtable[0] = vptr[-1];
				std::memcpy(&watch.vtable[1], vptr, sizeof(std::uintptr_t) * NATIVE_VTABLE_SLOTS);
				watch.original = reinterpret_cast<MarshallFn>(vptr[MARSHALL_SLOT]);
				watch.vtable[1 + MARSHALL_SLOT] = reinterpret_cast<std::uintptr_t>(SCRIPT_DISABLE_HOOKS[i]);
				watch.function = natives[i];
				std::atomic_ref<std::uintptr_t*>{ vptrSlot }.store(&watch.vtable[1]);
			}
			disableCommand = command;
			originalDisableCommand = command->executeFunction;
			REL::WriteSafeData(reinterpret_cast<std::uintptr_t>(&command->executeFunction), reinterpret_cast<std::uintptr_t>(&DisableCommandHook));
			scriptDisablesWatched = true;
			nextScriptWatchCheck = Clock::now() + SCRIPT_WATCH_EVERY;
			REX::INFO("WorkshopSync: Papyrus ObjectReference.Disable, DisableNoWait and DisableLinkChain and the disable command watched: a script's disable of a settler we put away is the game's, even on one disabled already");
			return true;
		}

		// The recount's count of a workbench's linked references, with those put away added (CountLinkedHook).
		bool InstallCountAway()
		{
			if (originalCountLinked) {
				return true;
			}
			const auto where = HookChain::Site(RECALCULATE_RESOURCES.id(), PutAwayCount::COUNT_CALL, COUNT_LINKED.address());
			const auto found = HookChain::AtCall(where, COUNT_LINKED.address());
			if (!HookChain::Note(found, "WorkshopSync: the workshop recount's count")) {
				REX::WARN("WorkshopSync: the workshop's recount doesn't count its linked references where 1.11.240 does (another plugin's patch?); our own runtime settlers at the host's settlements are left standing beside the host's, for put away they would not count and our own world would go on gaining more");
				return false;
			}
			auto& trampoline = REL::GetTrampoline();
			if (trampoline.free_size() < CALL_STUB) {
				REX::WARN("WorkshopSync: no room for the workshop recount's hook ({} bytes free); our own runtime settlers at the host's settlements are left standing beside the host's", trampoline.free_size());
				return false;
			}
			originalCountLinked = reinterpret_cast<CountLinkedFn>(found.target);  // first: a script thread may recount as the call is written
			trampoline.write_call<5>(where, reinterpret_cast<void*>(&CountLinkedHook));
			REX::INFO("WorkshopSync: the workshop's recount hooked: our own settlers put away at the host's settlements still count in our own world");
			return true;
		}

		// The Disable hook, the cell-detach sink and the recount's hook. Without all three, none of our settlers is put away: a
		// disable we could not tell from the game's, one we could not let go before its cell unloads, or one that would leave our
		// own world short of a settler, is not ours to make.
		void InstallSettlersAway()
		{
			if (settlersAwayReady) {
				return;
			}
			const auto slot = ACTOR_VTABLE.address() + sizeof(void*) * DISABLE_SLOT;
			const auto current = *reinterpret_cast<const std::uintptr_t*>(slot);
			if (current != ACTOR_DISABLE.address()) {
				REX::WARN("WorkshopSync: Actor's Disable (slot {:X} of {:X}) is {:X}, not 1.11.240's {:X} as read (another plugin's hook?); our own runtime settlers at the host's settlements are left standing",
					DISABLE_SLOT, ACTOR_VTABLE.address(), current, ACTOR_DISABLE.address());
				return;
			}
			if (!InstallCountAway()) {
				return;
			}
			auto& source = RE::CellAttachDetachEventSource::CellAttachDetachEventSourceSingleton::GetSingleton().source;
			source.RegisterSink(&settlersCellSink);
			originalActorDisable = reinterpret_cast<DisableFn>(current);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&ActorDisableHook));
			settlersAwayReady = true;
			REX::INFO("WorkshopSync: Actor's Disable hooked (slot {:X} of {:X}) and cells' detach watched: our own runtime settlers at the host's settlements can be put away for the session",
				DISABLE_SLOT, ACTOR_VTABLE.address());
		}

		// The dev command (wsputaway): what is put away, and a piece hidden or shown by hand for the experiment.
		std::string DescribePutAwayState()
		{
			return std::format("putaway: runners={} ours={} benches={} active={} switch={} walkThrough={} away={} shown={} calls={} keptOwn={} hosted={} settlersAway={} settlersPutAway={} settlersAgain={} settlersShown={} settlersWaits={} settlersSaved={} settlersGameDisabled={} settlersLeftGames={} settlersDetached={} settlersGuarded={} settlersTemporary={} settlersReady={} settlersScriptWatched={} settlersDropped={} settlersSwitches={} robotsPutAway={} turretsPutAway={} settlersHeld={} settlersRefused={} animalsPutAway={} settlersCounted={} settlersRecounted={}",
				RunnersKnown(), RunsAny() ? 1 : 0, PutAwayBenches().size(), PutAwayActive(), Config::Get().putAwayOwnSettlements, Config::Get().putAwayWalkThrough, putAway.Size(), putAwayShown, putAwayDone, keptOwnPieces.size(),
				hostSettlements.Owned().size(), settlersAway.Size(), settlersPutAway, settlersAgain, settlersShownAgain, settlersWaits, settlersSaved,
				settlersGameDisabled, settlersLeftGames, settlersDetached, settlersGuarded, settlersTemporarySeen.size(), settlersAwayReady, scriptDisablesWatched,
				settlersDroppedSeen.size(), settlersSwitchesSeen.size(), robotsPutAway, turretsPutAway, settlersHolds.Size(), settlersRefused, animalsPutAway, settlersCounted.load(std::memory_order_relaxed), settlersRecounted);
		}
	}
}
