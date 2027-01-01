#include "game/WorkshopParts.h"

#include "game/Drops.h"
#include "game/Equipment.h"
#include "game/HookChain.h"
#include "game/SaveGuard.h"
#include "game/WorkshopSync.h"
#include "Runtime.h"

// WorkshopSync's part for which pieces are powered: ours told to our friends, theirs shown on our copies, and what the host's
// game powers at its settlements. That no power grid of ours names a copy (the audit) is WorkshopSync.cpp's.
// What it shares with the rest is in WorkshopParts.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// The power handler (TESObjectREFR&, bool off), +38F0A0: what a grid runs on each piece it powers or no longer powers
		// (+3A8EB0, +3A8D20). For a piece with WorkshopCanBePowered: the scripts' OnPowerOn or OnPowerOff, "Powered" or
		// "Unpowered" to its graph, and its light switched. It reads no grid.
		constexpr REL::ID POWER_HANDLER{ 2195089 };
		// A reference's conveyor belt (BGSConveyorBelt::ConveyorBelt, kind 2 of its init actions, ExtraInitActions), as
		// Papyrus's conveyor natives use it (ObjectReference.ConveyorBeltOn, IsConveyorBeltOn: 1.11.240's script functions
		// jump straight to these). The find (+259210) gives the belt or null; running (+259170) whether it has one that runs;
		// set (+259120) sets it running or stopped (through +259D90: its flag, and its surface velocity on the 3D's belt
		// node), true if it has one. Nothing but Papyrus calls the set: the power handler (2195089) never touches a belt.
		constexpr REL::ID FIND_CONVEYOR_BELT{ 2189355 };
		constexpr REL::ID CONVEYOR_BELT_RUNS{ 2189353 };
		constexpr REL::ID SET_CONVEYOR_BELT{ 2189352 };

		// Our copies of friends' lights (LIGH) shown powered, by form ID: their light is made as the game makes a powered
		// workshop light's (LightPoweredHook). Under its own lock: the game makes lights on its loading threads too.
		std::mutex                        litLock;
		std::unordered_set<std::uint32_t> litCopies;
		// The pieces the plugins placed at the host's settlements that the host's game powers (WorkshopPower::Placed). Under
		// litLock too: the engine asks whether a piece is powered on its own threads.
		std::unordered_set<std::uint32_t> placedOn;

		bool HostPowers(std::uint32_t a_id)
		{
			std::scoped_lock l{ litLock };
			return placedOn.contains(a_id);
		}

		// ---- Power: which pieces are powered, across games ----------------------------------------------

		WorkshopPower::Reporter reporter;  // our pieces with power
		WorkshopPower::Mirror   mirror;    // what friends' games say of theirs
		WorkshopPower::Placed   placedPieces;  // what the host's game says of the pieces the plugins placed at its settlements
		WorkshopPower::Strays   strays;    // friends' copies our save holds that no session keeps, shown unpowered
		Clock::time_point       nextPowerAudit{};
		std::uint32_t           powerSent = 0;     // entries sent
		std::uint32_t           powerReceived = 0;  // entries received
		std::uint32_t           powerShown = 0;     // copies shown powered or not
		std::int64_t            pollUsMax = 0;

		// Whether the reference takes, makes or carries power.
		bool IsPowerPiece(const RE::TESObjectREFR& a_ref)
		{
			using generates_t = bool (*)(const RE::TESObjectREFR&);
			static Runtime::Relocation<generates_t> generates{ ITEM_GENERATES_POWER };
			return RE::PowerUtils::ItemIsPowerReceiver(&a_ref) || RE::PowerUtils::ItemIsPowerConnection(&a_ref) || generates(a_ref);
		}

		// A piece whose power friends are told: one we built (made at runtime), of which their games have a copy, or, in the
		// host's game, one the plugins placed at a settlement of the host's (WorkshopPower::Placed). Standing, one of a
		// workbench's workshop items, with power, and no wire, actor (a turret: its copy isn't shown powered) or copy.
		bool OwnPowerPiece(RE::TESObjectREFR& a_ref)
		{
			const auto base = a_ref.GetObjectReference();
			const auto id = a_ref.GetFormID();
			return (Protocol::IsRuntimeRef(id) || (Protocol::IsShareableRef(id) && Serves() && HostsBench(BenchOf(a_ref)))) && base && !IsWire(base) && !a_ref.As<RE::Actor>() && !a_ref.IsDisabled() && !a_ref.IsDeleted() &&
			       !IsCopy(&a_ref) && BenchOf(a_ref) && IsPowerPiece(a_ref);
		}

		// Our pieces with power, from the workshop items each workbench lists.
		void TrackOwnPower()
		{
			for (const auto bench : PowerBenches()) {
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				const bool                 placedToo = Serves() && HostsBench(bench);
				std::vector<std::uint32_t> ids;
				for (const auto& child : children->linkedChildren) {
					const auto ref = child.REFR.get();
					if (ref && child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD && !reporter.Tracks(ref->GetFormID()) &&
						(Protocol::IsRuntimeRef(ref->GetFormID()) || (placedToo && Protocol::IsShareableRef(ref->GetFormID())))) {
						ids.push_back(ref->GetFormID());
					}
				}
				for (const auto id : ids) {
					if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(id) }; ref && OwnPowerPiece(*ref)) {
						reporter.Track(id);
					}
				}
			}
		}

		struct ReporterEngine
		{
			std::optional<bool> Powered(std::uint32_t a_id)
			{
				using powered_t = bool (*)(RE::TESObjectREFR&);
				static Runtime::Relocation<powered_t>      isPowered{ IS_POWERED };
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!ref || !OwnPowerPiece(*ref)) {
					return std::nullopt;
				}
				return isPowered(*ref);
			}
		};

		void SendPower(Clock::time_point a_now)
		{
			const auto     start = Clock::now();
			ReporterEngine engine;
			const auto     entries = reporter.Poll(engine, a_now);
			pollUsMax = (std::max)(pollUsMax, std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
			for (auto& chunk : WorkshopPower::Chunks(entries)) {
				const auto count = chunk.size();
				std::scoped_lock l{ outLock };
				if (outgoing.Push({ Protocol::Encode(Protocol::PowerStates{ 0, std::move(chunk) }, Protocol::MessageType::kReportWorkshopPower), 0 })) {
					powerSent += static_cast<std::uint32_t>(count);
				}
			}
		}

		std::uint32_t graphRefused = 0;  // shows a copy's loaded graph didn't take and wasn't showing already (a try spent)
		std::uint32_t graphAlready = 0;  // shows a copy's loaded graph refused because it showed that already (WorkshopPower::RefusalShows)
		std::uint32_t graphWaits = 0;    // looks at a copy whose graph wasn't loaded yet (waited for, no try spent)
		std::uint32_t showsLogged = 0;   // shows written to the log (the first SHOWS_LOGGED of a session)
		constexpr std::uint32_t SHOWS_LOGGED = 32;

		bool IsLightBase(const RE::TESObjectREFR& a_ref)
		{
			const auto base = a_ref.GetObjectReference();
			return base && base->GetFormType() == RE::ENUM_FORM_ID::kLIGH;
		}

		// Whether the copy's model names an animation graph (a NIF's BSBehaviorGraphExtraData, "BGED"): the game loads
		// that graph after the 3D, on its own.
		bool NamesGraph(const RE::NiAVObject& a_model)
		{
			static const RE::BSFixedString& bged = *new RE::BSFixedString{ "BGED" };
			return a_model.HasExtraData(bged);
		}

		// The copy's loaded graph (its manager's first), or 0 while there is none.
		std::uintptr_t LoadedGraph(const RE::TESObjectREFR& a_ref)
		{
			RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
			if (!a_ref.GetAnimationGraphManagerImpl(manager) || !manager || manager->graph.size() == 0) {
				return 0;
			}
			return reinterpret_cast<std::uintptr_t>(manager->graph[0].get());
		}

		// A friend's piece shown powered or not, as the game's own powering shows one (Workshop's power handler, 2195089),
		// without the handler itself: that fires the power events, and the scripts on a copy (a workshop object's, a radio
		// beacon's) would act on them as if it were ours.
		//
		// A light (LIGH: the light bulb, the industrial light) is lit by switching its light (SwitchLight, which the handler
		// calls and which does nothing for any other form). Every other piece, the activator lights among them (the
		// construction light, the light box, the high-tech lights, the strobe), shows its power through its animation graph,
		// told "Powered" or "Unpowered". False while it has no 3D, or when its graph is loaded and doesn't take the event
		// and isn't showing it already (Mirror tries again); a piece with no graph and no light has nothing more to show. A
		// graph refuses an event it has no move for from where it stands: one that refuses "Unpowered" is dark already, and
		// one that refuses "Powered" lit already, unless we told it the other way (it may still be turning): see
		// WorkshopPower::RefusalShows.
		//
		// A light's base may make its light only while Workshop::IsPowered says the reference is powered (the light bulb's
		// does): no copy is ever, so its light is made only because it is in litCopies (LightPoweredHook), which it is put in
		// before its light is switched on, and taken out of before it is switched off. The switch is asked for only when the
		// light isn't as wanted (SwitchLight with "off" makes a light where there is none) and is done a frame later (a task):
		// a light shown on while the removal asked for a moment before is still to come goes dark after all, which the
		// Mirror sees (Holds) and shows again.
		//
		// For a save (a_forSave), a light's light is let be and only its graph is shown unpowered: the light (ExtraLight) is
		// the game's at runtime and no save keeps it, and a load makes it again only for one in litCopies, which the load
		// empties (BeforeLoad). Switching it off and on around the save is what left the rig's bulb dark at every other save:
		// the off's removal ran after the on, which found the light still there.
		//
		// A conveyor belt (Contraptions Workshop's belts: the engine's conveyor on the reference, made running with its 3D
		// when the model asks for one, +50A47B, or by a script's ApplyConveyorBelt) runs or stops only as Papyrus says
		// (ConveyorBeltOn: nothing native calls it, and the power handler doesn't touch it), so by the belt's own script on
		// the power events, which a copy never gets. A copy's belt stayed as its script left it, whatever its builder's game
		// said (a 0.11.1 report: conveyors built and powered, not running on the friend's screen). Now it is set as
		// ConveyorBeltOn sets it (its native, at once, no events), for a save's hush too (unlike a light's light: nothing is
		// left to run after it). Its script may set it again after our show (a copy is never powered for it): Holds sees
		// that and the Mirror shows it again.
		using Took = WorkshopPower::Took;

		// What we last told each copy's graph. Emptied with the copies (Reset, a load, the world gone); a copy's entry goes
		// with it.
		WorkshopPower::GraphsTold graphsTold;

		void ForgetGraphTold(std::uint32_t a_copy) { graphsTold.Forget(a_copy); }

		void SetLit(std::uint32_t a_copy, bool a_lit)
		{
			std::scoped_lock l{ litLock };
			if (a_lit) {
				litCopies.insert(a_copy);
			} else {
				litCopies.erase(a_copy);
			}
		}

		bool HasLight(const RE::TESObjectREFR& a_ref)
		{
			return a_ref.extraList && a_ref.extraList->HasType(RE::EXTRA_DATA_TYPE::kLight);
		}

		std::uint32_t beltsSwitched = 0;  // copies' conveyor belts set running or stopped (ShowPoweredHow)

		// Whether the reference's conveyor belt runs, or none if it has none (no init actions, or none a conveyor). Its
		// extra data's lock is taken by the engine's find, as Papyrus's ConveyorBeltOn and IsConveyorBeltOn take it.
		std::optional<bool> BeltRuns(RE::TESObjectREFR& a_ref)
		{
			using find_t = void* (*)(RE::TESObjectREFR&);
			using runs_t = bool (*)(RE::TESObjectREFR&);
			static REL::Relocation<find_t> find{ FIND_CONVEYOR_BELT };
			static REL::Relocation<runs_t> runs{ CONVEYOR_BELT_RUNS };
			if (!a_ref.extraList || !a_ref.extraList->HasType(RE::EXTRA_DATA_TYPE::kInitActions) || !find(a_ref)) {
				return std::nullopt;
			}
			return runs(a_ref);
		}

		// Sets the reference's conveyor belt running or stopped, if it has one: false if it has none.
		bool SetBelt(RE::TESObjectREFR& a_ref, bool a_on)
		{
			using set_t = bool (*)(RE::TESObjectREFR&, bool);
			static REL::Relocation<set_t> set{ SET_CONVEYOR_BELT };
			const auto runs = BeltRuns(a_ref);
			if (!runs) {
				return false;
			}
			if (*runs != a_on && set(a_ref, a_on)) {
				++beltsSwitched;
			}
			return true;
		}

		Took ShowPoweredHow(RE::TESObjectREFR& a_copy, bool a_on, bool a_forSave = false)
		{
			static const RE::BSFixedString&       powered = *new RE::BSFixedString{ "Powered" };
			static const RE::BSFixedString&       unpowered = *new RE::BSFixedString{ "Unpowered" };
			using switch_t = void (*)(RE::TESObjectREFR&, bool);
			static Runtime::Relocation<switch_t>      switchLight{ SWITCH_LIGHT };
			WorkshopPower::ShowParts parts;
			parts.model = a_copy.Get3D() != nullptr;
			if (!parts.model) {
				return WorkshopPower::Outcome(parts, a_on);
			}
			// A copy that is an actor (a turret, a robot) is shown only once the engine has its graph settled (Equipment::ReadyForGraph);
			// until then it counts as one with no model yet, which is tried again.
			if (const auto copyActor = a_copy.As<RE::Actor>(); copyActor && !Equipment::ReadyForGraph(copyActor, "workshop power graph event")) {
				parts.model = false;
				return WorkshopPower::Outcome(parts, a_on);
			}
			const auto id = a_copy.GetFormID();
			parts.light = IsLightBase(a_copy);
			if (parts.light && !a_forSave) {
				if (IsCopy(&a_copy)) {
					SetLit(id, a_on);  // first: switching it on makes its light, which asks LightPoweredHook
				}
				if (HasLight(a_copy) != a_on) {
					switchLight(a_copy, !a_on);
				}
			}
			parts.belt = !parts.light && SetBelt(a_copy, a_on);
			const auto graph = LoadedGraph(a_copy);
			parts.graph = graph != 0;
			if (parts.graph) {
				parts.graphTook = a_copy.NotifyAnimationGraphImpl(a_on ? powered : unpowered);
				if (parts.graphTook) {
					graphsTold.Took(id, graph, a_on);
				} else if (graphsTold.Refused(id, graph, a_on)) {
					parts.alreadyShows = true;
					++graphAlready;
				}
			}
			const auto took = WorkshopPower::Outcome(parts, a_on);
			if (took == Took::kRefused) {
				++graphRefused;
			}
			return took;
		}

		bool ShowPowered(RE::TESObjectREFR& a_copy, bool a_on)
		{
			return WorkshopPower::ShowCounts(ShowPoweredHow(a_copy, a_on));
		}

		// A copy's 3D as shows of its power go by it (WorkshopPower::Drawing): see MirrorEngine::Drawn.
		std::uintptr_t DrawingOf(RE::TESObjectREFR& a_ref)
		{
			const auto model = a_ref.Get3D();
			if (!model) {
				return 0;
			}
			const bool namesGraph = !IsLightBase(a_ref) && NamesGraph(*model);
			const auto graph = LoadedGraph(a_ref);
			if (model->parent && namesGraph && graph == 0) {
				++graphWaits;
			}
			return WorkshopPower::Drawing(reinterpret_cast<std::uintptr_t>(model), model->parent != nullptr, namesGraph, graph);
		}

		// The save's hush (BeforeSave), for its log line: what the game made of each copy shown unpowered (by Took), how long
		// the longest took, and, while the dev channel asks (`wspower hushlog on`), a line for each copy before it is touched,
		// so a crash in the middle of one names the copy in the log's last line.
		constexpr std::size_t                 TOOK_KINDS = 8;  // WorkshopPower::Took's values
		std::array<std::uint32_t, TOOK_KINDS> hushTook{};      // the last save's hush
		std::int64_t                          hushUsLast = 0;
		std::int64_t                          hushUsMax = 0;
		bool                                  hushLogEach = false;

		struct MirrorEngine
		{
			bool forSave = false;  // shows for a save's hush (ShowPoweredHow: a light's light is let be)

			RE::NiPointer<RE::TESObjectREFR> CopyOf(const WorkshopPower::Key& a_key)
			{
				const auto it = copies.find(a_key);
				auto       ref = it != copies.end() ? Live(it->second) : RE::NiPointer<RE::TESObjectREFR>{};
				if (!ref || !IsCopy(ref.get()) || ref->As<RE::Actor>() || ref->IsDisabled()) {
					return {};
				}
				return ref;
			}

			// Not drawn while its 3D isn't in the scene yet (no parent node), nor while the graph its model names isn't
			// loaded yet (a light's isn't waited for: its light is what's switched): nothing it is shown would hold, and
			// Mirror waits for it without spending a try, however long its cell or its graph takes to come in. Drawn anew
			// when its graph is made anew, too: a new graph starts unpowered (WorkshopPower::Drawing).
			std::uintptr_t Drawn(const WorkshopPower::Key& a_key)
			{
				const auto ref = CopyOf(a_key);
				return ref ? DrawingOf(*ref) : 0;
			}

			// A light's light there while it is shown on, and gone while shown off; a conveyor belt running while shown on,
			// and stopped while shown off (its own script may have set it since); anything else holds what it was shown (its
			// graph keeps it; one drawn anew is Drawn's).
			bool Holds(const WorkshopPower::Key& a_key, bool a_on)
			{
				const auto ref = CopyOf(a_key);
				if (!ref || !ref->Get3D()) {
					return true;
				}
				if (IsLightBase(*ref)) {
					// For a save a light's light is let be (ShowPoweredHow: no save keeps it), so the hush never asks after it.
					return forSave || WorkshopPower::StillShows(HasLight(*ref), std::nullopt, a_on);
				}
				return WorkshopPower::StillShows(std::nullopt, BeltRuns(*ref), a_on);
			}

			bool Show(const WorkshopPower::Key& a_key, bool a_on)
			{
				const auto ref = CopyOf(a_key);
				if (!ref) {
					return false;
				}
				if (forSave && hushLogEach) {
					const auto base = ref->GetObjectReference();
					const auto cell = ref->GetParentCell();
					REX::INFO("WorkshopSync: hush: friend's piece {:08X} (player {} piece {:08X}, base {:08X}, cell {:08X}, graph {}) to be shown off for the save", ref->GetFormID(),
						a_key.first, a_key.second, base ? base->GetFormID() : 0, cell ? cell->GetFormID() : 0, LoadedGraph(*ref) != 0 ? "loaded" : "none");
				}
				const auto took = ShowPoweredHow(*ref, a_on, forSave);
				if (forSave && static_cast<std::size_t>(took) < TOOK_KINDS) {
					++hushTook[static_cast<std::size_t>(took)];
				}
				if (showsLogged < SHOWS_LOGGED && took != Took::kNoModel) {
					++showsLogged;
					static constexpr std::array<const char*, 8> how{ "no 3D", "light switched", "graph took", "graph refused (tried again)", "no light, belt or graph",
						"graph dark already (never lit)", "graph lit already", "belt set" };
					REX::INFO("WorkshopSync: friend's piece {:08X} (player {} piece {:08X}) shown {}: {}", ref->GetFormID(), a_key.first, a_key.second, a_on ? "on" : "off",
						how[static_cast<std::size_t>(took)]);
				}
				if (!WorkshopPower::ShowCounts(took)) {
					return false;
				}
				++powerShown;
				return true;
			}
		};

		// A friend's copy our save holds that no session keeps (WorkshopPower::Strays): marked as every copy is (the block
		// keyword, saved with it), made at runtime, no copy we keep or wait to delete, no piece of ours (linked to a workbench,
		// or a workbench), no actor (a turret) and no drop's copy, and one with power to show: a generator, a light, a pylon.
		// Within STRAY_RANGE of the player: a sound is heard from no further.
		constexpr float STRAY_RANGE = 8192.0f;

		struct StrayEngine
		{
			std::vector<std::uint32_t> Found()
			{
				std::vector<std::uint32_t> found;
				const auto                 tes = RE::TES::GetSingleton();
				const auto                 player = RE::PlayerCharacter::GetSingleton();
				if (!tes || !player) {
					return found;
				}
				tes->ForEachReferenceInRange(player->data.location, STRAY_RANGE, [&](RE::TESObjectREFR* a_ref) {
					if (a_ref && Protocol::IsRuntimeRef(a_ref->GetFormID()) && !a_ref->IsDisabled() && !a_ref->IsDeleted() && !a_ref->As<RE::Actor>() && !IsCopy(a_ref) &&
						!InGraveyard(a_ref) && !Drops::IsCopyRef(a_ref->GetFormID()) && Blocked(*a_ref) && !IsWorkshopObject(a_ref) && IsPowerPiece(*a_ref)) {
						found.push_back(a_ref->GetFormID());
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
				std::ranges::sort(found);
				return found;
			}

			std::uintptr_t Drawn(std::uint32_t a_id)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
				return ref ? DrawingOf(*ref) : 0;
			}

			bool Show(std::uint32_t a_id)
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
				if (!ref) {
					return false;
				}
				const auto took = ShowPoweredHow(*ref, false);
				if (!WorkshopPower::ShowCounts(took)) {
					return false;
				}
				const auto base = ref->GetObjectReference();
				REX::INFO("WorkshopSync: stray copy {:08X} (base {:08X}) that no session keeps shown unpowered (an older save's, or a piece its builder no longer has): {}", a_id,
					base ? base->GetFormID() : 0, took == WorkshopPower::Took::kDark ? "dark already" : "took it");
				return true;
			}
		};

		// In a session and out of one: a stray is the save's, whoever is here.
		void HushStrays(Clock::time_point a_now)
		{
			if (!AuditSettled()) {
				return;
			}
			StrayEngine engine;
			strays.Sweep(engine, a_now);
		}

		struct PlacedEngine
		{
			// One of our workbench's pieces with power, here and no copy.
			static RE::NiPointer<RE::TESObjectREFR> Find(std::uint32_t a_id)
			{
				RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!ref || ref->IsDisabled() || ref->IsDeleted() || ref->As<RE::Actor>() || IsCopy(ref.get()) || !BenchOf(*ref) || !IsPowerPiece(*ref)) {
					return {};
				}
				return ref;
			}

			std::uintptr_t Drawn(std::uint32_t a_id)
			{
				const auto ref = Find(a_id);
				return ref ? DrawingOf(*ref) : 0;
			}

			bool OwnPowered(std::uint32_t a_id)
			{
				using powered_t = bool (*)(RE::TESObjectREFR&);
				static Runtime::Relocation<powered_t> isPowered{ IS_POWERED };
				const auto                        ref = Find(a_id);
				return ref && isPowered(*ref);
			}

			void Tell(std::uint32_t a_id, bool a_on)
			{
				using handler_t = void (*)(RE::TESObjectREFR&, bool);
				static Runtime::Relocation<handler_t> handler{ POWER_HANDLER };
				if (const auto ref = Find(a_id)) {
					REX::INFO("WorkshopSync: {:08X}, a piece of the host's settlement every game has: the host's game {} it, and so does ours", a_id, a_on ? "powers" : "no longer powers");
					handler(*ref, !a_on);
				}
			}

			void Show(std::uint32_t a_id)
			{
				if (const auto ref = Find(a_id)) {
					ShowPowered(*ref, true);
				}
			}
		};

		void PowerFrame(Clock::time_point a_now)
		{
			PlacedEngine placedEngine;
			placedPieces.Refresh(placedEngine, a_now);
			if (a_now >= nextPowerAudit) {
				nextPowerAudit = a_now + WorkshopPower::AUDIT_EVERY;
				AuditPower("session");
				TrackOwnPower();
			}
			SendPower(a_now);
			MirrorEngine engine;
			mirror.Refresh(engine, a_now);
			HushStrays(a_now);
		}

		// For a save.
		void HushPower()
		{
			// A copy shown powered is saved running (its graph keeps the state), and a load brings it back running with no
			// session to stop it: shown unpowered for the save, powered again after (AfterSave). A light's light is let be (no
			// save keeps it: ShowPoweredHow).
			MirrorEngine engine;
			engine.forSave = true;
			hushTook.fill(0);
			const auto start = Clock::now();
			mirror.Hush(engine, start);
			hushUsLast = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
			hushUsMax = (std::max)(hushUsMax, hushUsLast);
			// What it touched and what it let be, whenever there is a copy to look at: a save in a big settlement says how many
			// of its copies the save went through, and a crash just after has the count in the log before it.
			const auto& t = mirror.LastHush();
			if (t.kept > 0) {
				const auto took = [](Took a_took) { return hushTook[static_cast<std::size_t>(a_took)]; };
				REX::INFO("WorkshopSync: {} friends' pieces shown unpowered for the save (graph took {}, graph dark already {}, belt stopped {}, light or nothing to show {}) of {} "
						  "kept, {} powered, {} unpowered but running stopped; let be: {} still hushed, {} not shown yet, {} not drawn here, {} the game refused; {:.2f} ms",
					t.hushed, took(Took::kGraph), took(Took::kDark), took(Took::kBelt), took(Took::kLight) + took(Took::kNothing) + took(Took::kLit), t.kept, t.powered,
					t.stopped, t.stillHushed, t.notShown, t.notDrawn, t.refused, static_cast<double>(hushUsLast) / 1000.0);
			}
		}

		// What a copy of ours shows of its power, for wsinfo.
		std::string ShownPowerText(const RE::TESObjectREFR& a_copy)
		{
			std::string out;
			// What shows its power here: its graph (loaded, still loading, or none named, and what we last told it) and,
			// for a light, whether its light is made (the game gives a lit light an ExtraLight) and whether we show it
			// powered (LightPoweredHook lets its light be made).
			const auto model = a_copy.Get3D();
			const bool namesGraph = model && NamesGraph(*model);
			const auto graph = LoadedGraph(a_copy);
			static constexpr std::array<const char*, 3> told{ "nothing", "Powered", "Unpowered" };
			out += std::format(" graph={} told={}", graph != 0 ? "loaded" : namesGraph ? "loading" : "none",
				told[static_cast<std::size_t>(graphsTold.Of(a_copy.GetFormID(), graph))]);
			if (IsLightBase(a_copy)) {
				bool shownLit = false;
				{
					std::scoped_lock l{ litLock };
					shownLit = litCopies.contains(a_copy.GetFormID());
				}
				out += std::format(" lit={} shownLit={}", a_copy.extraList && a_copy.extraList->HasType(RE::EXTRA_DATA_TYPE::kLight) ? "yes" : "no", shownLit ? "yes" : "no");
			}
			return out;
		}

		std::optional<bool> PoweredHere(std::uint32_t a_id)
		{
			ReporterEngine engine;
			return engine.Powered(a_id);
		}

		// TESObjectLIGH's light maker (+454880 in 1.11.240): makes a light reference's light (its ExtraLight), called by the
		// light's 3D load and by SwitchLight's task (+500260) when a light is switched on. For a base flagged to wait for power
		// (OBJ_LIGH flag 0x20: the light bulb 000560DF has 0x21) or a reference flagged so, it first asks Workshop::IsPowered
		// (2194916) and makes no light if that says no: a workshop item off our power grids (a bench link, a powered grid)
		// isn't powered, and our copy of a friend's bulb is on none. So the bulb's graph took "Powered" and its mesh glowed,
		// but it never had a light (the rig: no ExtraLight on the copy, which the builder's powered bulb has).
		constexpr REL::ID     GENERATE_LIGHT{ 2198256 };
		constexpr std::size_t GENERATE_LIGHT_IS_POWERED_CALL = 0x1A9;  // E8 to Workshop::IsPowered (+382530)

		using IsPoweredFn = bool (*)(RE::TESObjectREFR&);
		IsPoweredFn                originalLightPowered = nullptr;
		std::atomic<std::uint32_t> copyLightsMade{ 0 };  // lights made for copies shown powered

		// The light maker's power check: the game's answer, or, for one of our copies shown powered (litCopies), yes. On the
		// thread that makes the light (the main thread or a loader's): the copies are read under their lock.
		bool LightPoweredHook(RE::TESObjectREFR& a_ref)
		{
			if (originalLightPowered(a_ref) || HostPowers(a_ref.GetFormID())) {
				return true;
			}
			{
				std::scoped_lock l{ litLock };
				if (!litCopies.contains(a_ref.GetFormID())) {
					return false;
				}
			}
			if (!IsCopy(&a_ref)) {
				return false;  // a lost copy's ID, another light's now
			}
			copyLightsMade.fetch_add(1);
			return true;
		}

		// The engine's test of whether a workshop piece can produce now (+3868C0 in 1.11.240), which Papyrus'
		// CanProduceForWorkshop and the workbench's recount go by, asks Workshop::IsPowered of a piece that needs power. The
		// Castle's radio (MinutemenCentralScript.UpdateRadioStationStatus) goes by it alone.
		constexpr REL::ID     CAN_PRODUCE{ 2194986 };
		constexpr std::size_t CAN_PRODUCE_IS_POWERED_CALL = 0xBC;  // E8 to Workshop::IsPowered (+382530)

		IsPoweredFn originalProducePowered = nullptr;

		// The game's answer, or yes for a piece the plugins placed at the host's settlement that the host's game powers
		// (WorkshopPower::Placed). Any thread.
		bool ProducePoweredHook(RE::TESObjectREFR& a_ref)
		{
			return originalProducePowered(a_ref) || HostPowers(a_ref.GetFormID());
		}
	}

	void InstallProduce()
	{
		if (originalProducePowered) {
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the produce check's hook ({} bytes free); the Castle's radio stays off here when the host powers it", trampoline.free_size());
			return;
		}
		const auto site = HookChain::Site(CAN_PRODUCE.id(), CAN_PRODUCE_IS_POWERED_CALL, IS_POWERED.address());
		if (!HookChain::Note(HookChain::AtCall(site, IS_POWERED.address()), "WorkshopSync: the produce check's IsPowered")) {
			REX::WARN("WorkshopSync: the produce check doesn't ask Workshop::IsPowered where 1.11.240 does (another plugin's patch?); the Castle's radio stays off here when the host powers it");
			return;
		}
		originalProducePowered = reinterpret_cast<IsPoweredFn>(trampoline.write_call<5>(site, &ProducePoweredHook));
		REX::INFO("WorkshopSync: produce check hooked ({:X}+{:X}): what the host powers at its settlements counts as powered here", CAN_PRODUCE.address(), CAN_PRODUCE_IS_POWERED_CALL);
	}

	void InstallLights()
	{
		if (originalLightPowered) {
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the light maker's hook ({} bytes free); a friend's light bulb glows but casts no light here", trampoline.free_size());
			return;
		}
		const auto site = HookChain::Site(GENERATE_LIGHT.id(), GENERATE_LIGHT_IS_POWERED_CALL, IS_POWERED.address());
		if (!HookChain::Note(HookChain::AtCall(site, IS_POWERED.address()), "WorkshopSync: the light maker's IsPowered")) {
			REX::WARN("WorkshopSync: the light maker doesn't ask Workshop::IsPowered where 1.11.240 does (another plugin's patch?); a friend's light bulb glows but casts no light here");
			return;
		}
		originalLightPowered = reinterpret_cast<IsPoweredFn>(trampoline.write_call<5>(site, &LightPoweredHook));
		REX::INFO("WorkshopSync: light maker hooked ({:X}+{:X}): a friend's light shown powered here casts its light", GENERATE_LIGHT.address(), GENERATE_LIGHT_IS_POWERED_CALL);
	}

	void ApplyPower(const Protocol::PowerStates& a_power)
	{
		if (!Available()) {
			return;
		}
		const bool hosts = HostsReport(a_power.playerId);
		for (const auto& entry : a_power.entries) {
			if (Protocol::IsRuntimeRef(entry.refId)) {
				mirror.Set(a_power.playerId, entry);
			} else if (hosts && placedPieces.Set(entry)) {
				std::scoped_lock l{ litLock };
				if (entry.powered) {
					placedOn.insert(entry.refId);
				} else {
					placedOn.erase(entry.refId);
				}
			}
		}
		powerReceived += static_cast<std::uint32_t>(a_power.entries.size());
	}

	bool SetPowerWantForDev(std::uint32_t a_player, std::uint32_t a_ref, bool a_powered)
	{
		return mirror.Set(a_player, WorkshopPower::Entry{ a_ref, a_powered });
	}

	std::string SetHushLogForDev(bool a_each)
	{
		hushLogEach = a_each;
		return std::format("hushlog={}", a_each ? "on" : "off");
	}

	bool ShowPoweredForDev(RE::TESObjectREFR* a_ref, bool a_on)
	{
		return a_ref && ShowPowered(*a_ref, a_on);
	}
}
