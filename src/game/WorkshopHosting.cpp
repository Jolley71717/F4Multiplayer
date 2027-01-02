#include "game/WorkshopShared.h"

#include "game/WorkshopSync.h"

// WorkshopSync's part for the host's game serving a friend: the piece built, the wire strung, the scrap, the store and the move
// a friend asked for, made on our own pieces and answered.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// ---- The host's side ------------------------------------------------------------------------------

		void SendAnswer(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why, std::uint32_t a_made)
		{
			PushShared(Protocol::Encode(Protocol::WorkshopAnswer{ a_request.seq, a_request.playerId, a_request.op, a_why, a_request.workshop, a_made }, Protocol::MessageType::kReportWorkshopAnswer));
		}

		void Answer(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why, std::uint32_t a_made)
		{
			if (waitedRefusals.Said(a_request, a_why)) {  // still away: answered as before, and not said again
				SendAnswer(a_request, a_why, a_made);
				return;
			}
			waitedRefusals.Note(a_request, a_why);
			if (a_why == Protocol::WorkshopAnswer::Why::kApplied) {
				waitedBuilt.Done(a_request, a_made, Clock::now());
			}
			++(a_why == Protocol::WorkshopAnswer::Why::kApplied ? requestsServed : requestsRefused);
			if (a_why == Protocol::WorkshopAnswer::Why::kApplied && (a_request.op == Protocol::WorkshopRequestOp::kBuild || a_request.op == Protocol::WorkshopRequestOp::kWire)) {
				served.Made(a_request, a_made);  // asked again (the friend's link failed), answered again with this piece
			}
			if (Protocol::WorkshopRequestOp::IsEdit(a_request.op) && (a_why == Protocol::WorkshopAnswer::Why::kApplied || a_why == Protocol::WorkshopAnswer::Why::kFailed)) {
				served.Ran(a_request, a_why, a_made);  // ...and a scrap, a store or a move that ran never runs again
			}
			REX::INFO("WorkshopSync: player {}'s request {} ({}) at workbench {:08X}: {}{}", a_request.playerId, a_request.seq,
				Protocol::OpName(a_request.op), a_request.workshop, Protocol::Name(a_why),
				a_made != 0 ? std::format(", {} {:08X}", a_request.op == Protocol::WorkshopRequestOp::kScrap ? "scrapped" : a_request.op == Protocol::WorkshopRequestOp::kStore ? "stored" : a_request.op == Protocol::WorkshopRequestOp::kMove ? "moved" : "made", a_made) : std::string{});
			if (answersLost && (a_request.op == Protocol::WorkshopRequestOp::kBuild || a_request.op == Protocol::WorkshopRequestOp::kWire || Protocol::WorkshopRequestOp::IsEdit(a_request.op))) {
				REX::INFO("WorkshopSync: player {}'s request {} answered, the answer not sent (wsmode lose: a lost answer)", a_request.playerId, a_request.seq);
				return;
			}
			SendAnswer(a_request, a_why, a_made);
		}

		// A piece of ours (not a copy, not one being made) of a build request's base at its workbench, standing at its spot with
		// its angles: made for it before our game reloaded or started again (Served is empty then), its answer lost. 0: none.
		std::uint32_t OurPieceAtSpot(const Protocol::WorkshopRequest& a_request)
		{
			Protocol::WorkshopItem item;
			item.workshop = a_request.workshop;
			item.base = a_request.base;
			std::copy(a_request.position.begin(), a_request.position.end(), item.position);
			const auto found = AtSpot(item, [&](RE::TESObjectREFR* a_ref) {
				const auto bench = BenchOf(*a_ref);
				if (!bench || bench->GetFormID() != a_request.workshop ||
					std::ranges::any_of(making, [&](const Making& a_making) { return a_making.ref.get().get() == a_ref; }) ||
					served.GaveToAnother(a_ref->GetFormID(), a_request)) {
					return false;
				}
				const auto now = TransformOf(*a_ref);
				auto       asked = now;  // (the place is AtSpot's: within ADOPT_RADIUS)
				std::copy(a_request.rotation.begin(), a_request.rotation.end(), asked.rotation);
				asked.scale = a_request.scale;
				return WorkshopMove::Same(now, asked);
			});
			return found ? found->GetFormID() : 0;
		}

		std::vector<Unbound> placedUnbound;

		// Tells a friend's piece that a player placed it, when a script of it has a property for that; what was done.
		PlacedByPlayer::Do TellPlacedByPlayer(RE::TESObjectREFR& a_ref, Clock::duration a_since)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm) {
				return PlacedByPlayer::Do::kNothing;
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), &a_ref);
			std::vector<RE::BSTSmartPointer<RE::BSScript::Object>> scripts;  // read once the VM's lock of the bound ones is let go
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				const auto type = a_object ? a_object->type.get() : nullptr;
				if (type && _stricmp(type->GetName(), "ObjectReference") != 0) {
					scripts.emplace_back(a_object);
				}
				return Papyrus::BOUND_NEXT;
			} };
			if (handle != handles.EmptyHandle()) {
				vm->ForEachBoundObject(handle, visit);
			}
			PlacedByPlayer::Look    look{ .bound = !scripts.empty() };
			RE::BSScript::Variable* flag = nullptr;
			std::string             script;
			for (const auto& object : scripts) {
				const auto value = object->GetProperty(RE::BSFixedString{ PlacedByPlayer::PROPERTY });
				if (value && value->is<bool>()) {
					flag = value;
					script = object->type->GetName();
					look.value = RE::BSScript::get<bool>(*value);
					break;
				}
			}
			if (!look.bound) {
				const auto names = BaseScripts::Of(a_ref.GetObjectReference());
				look.carries = names && !names->empty();
			}
			const auto next = PlacedByPlayer::Next(look, a_since);
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(a_since).count();
			if (flag && (next == PlacedByPlayer::Do::kSet || next == PlacedByPlayer::Do::kSetLate)) {
				*flag = true;
				if (next == PlacedByPlayer::Do::kSet) {
					REX::INFO("WorkshopSync: {:08X}, a friend's build: its {}.{} set, as a player placed it ({} ms after)", a_ref.GetFormID(), script, PlacedByPlayer::PROPERTY, ms);
				} else {
					REX::WARN("WorkshopSync: {:08X}, a friend's build: its {}.{} set only {} ms after it was placed: its script may have read it before", a_ref.GetFormID(), script,
						PlacedByPlayer::PROPERTY, ms);
				}
			} else if (next == PlacedByPlayer::Do::kGiveUp) {
				REX::WARN("WorkshopSync: {:08X}, a friend's build: no script bound to it {} ms after it was placed; not looked at for {} again", a_ref.GetFormID(), ms, PlacedByPlayer::PROPERTY);
			}
			return next;
		}

		void PlacedByPlayerFrame(Clock::time_point a_now)
		{
			std::erase_if(placedUnbound, [&](const Unbound& a_one) {
				const auto ref = a_one.ref.get();
				return !ref || ref->IsDeleted() || TellPlacedByPlayer(*ref, a_now - a_one.since) != PlacedByPlayer::Do::kWait;
			});
		}

		// The engine's placement steps on a piece of ours, as SharedWorkshop::Finish drives them.
		struct FinishEngine
		{
			RE::TESObjectREFR& ref;
			RE::TESObjectREFR& bench;
			bool               forFriend;  // built for a friend (PlacedByPlayer), not our own
			std::string        log;

			BenchScope Bench() { return BenchScope{ bench }; }

			void Do(SharedWorkshop::Step a_step)
			{
				using ref_t = void (*)(RE::TESObjectREFR&);
				using link_t = void (*)(RE::TESObjectREFR&, bool, RE::TESObjectREFR*);
				using furniture_t = void (*)(RE::TESObjectREFR&, bool);
				using snapped_t = void (*)(RE::Workshop::ContextData&, RE::TESObjectREFR&, RE::Workshop::PlacementItemData&);
				using clear_t = void (*)(RE::Workshop::PlacementItemData*);
				using extra_t = void (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&);
				using navmesh_t = void (*)(RE::TESObjectREFR*, bool);
				using source_t = RE::BSTEventSource<RE::Workshop::ItemPlacedEvent>* (*)();
				static REL::Relocation<link_t>      link{ SET_IS_WORKSHOP_ITEM };
				static REL::Relocation<ref_t>       budget{ BUDGET_ADD_OBJECT };
				static REL::Relocation<ref_t>       makeStatic{ MAKE_REFERENCE_STATIC };
				static REL::Relocation<furniture_t> furniture{ SET_FURNITURE_USED };
				static REL::Relocation<snapped_t>   snapped{ CHECK_SNAPPED_POWER };
				static REL::Relocation<clear_t>     clear{ PLACEMENT_DATA_CLEAR };
				static REL::Relocation<extra_t>     addItem{ EXTRA_ADD_ITEM };
				static REL::Relocation<ref_t>       terminals{ ESTABLISH_TERMINAL_LINKS };
				static REL::Relocation<navmesh_t>   navmesh{ UPDATE_DYNAMIC_NAVMESH };
				static REL::Relocation<ref_t>       powerRating{ CALCULATE_POWER_RATING };
				static REL::Relocation<ref_t>       recount{ RECALCULATE_RESOURCES };
				static REL::Relocation<source_t>    source{ PLACED_EVENT_SOURCE };
				log += std::format("{}{}", log.empty() ? "" : " ", SharedWorkshop::Name(a_step));
				switch (a_step) {
				case SharedWorkshop::Step::kLink:
					link(ref, true, &bench);
					if (BenchOf(ref) != &bench) {
						log += "(not taken)";  // issue 1458: tells a link that never took from one cut later
					}
					break;
				case SharedWorkshop::Step::kBudget: {
					BudgetScope totals{ bench };  // the bench's own totals (not another settlement's, nor 0 after a load), plus this piece
					budget(ref);
					break;
				}
				case SharedWorkshop::Step::kStatic:
					makeStatic(ref);
					break;
				case SharedWorkshop::Step::kFurniture:
					furniture(ref, false);
					break;
				case SharedWorkshop::Step::kSnap: {
					// A placement data of our own for the piece's connect points (PlacementItemData::Set reads them off the 3D):
					// the engine's memory, never run through a C++ destructor, cleared by the engine's own Clear (which frees
					// what Set made).
					const auto player = RE::PlayerCharacter::GetSingleton();
					if (!player || !player->parentCell) {
						log += "(no player cell)";
						break;
					}
					const auto memory = RE::aligned_alloc(alignof(RE::Workshop::PlacementItemData), sizeof(RE::Workshop::PlacementItemData));
					if (!memory) {
						log += "(no memory)";
						break;
					}
					std::memset(memory, 0, sizeof(RE::Workshop::PlacementItemData));
					const auto data = static_cast<RE::Workshop::PlacementItemData*>(memory);
					RE::Workshop::ContextData context{ player };
					data->Set(ref);
					snapped(context, ref, *data);
					clear(data);
					RE::aligned_free(memory);
					break;
				}
				case SharedWorkshop::Step::kAddItem:
					if (const auto data = WorkshopDataOf(&bench)) {
						addItem(data, ref);
					} else {
						log += "(no workshop data)";
					}
					break;
				case SharedWorkshop::Step::kTerminals:
					terminals(ref);
					break;
				case SharedWorkshop::Step::kNavmesh:
					navmesh(&ref, true);
					break;
				case SharedWorkshop::Step::kPower:
					powerRating(bench);
					break;
				case SharedWorkshop::Step::kResources:
					recount(bench);
					break;
				case SharedWorkshop::Step::kEvent:
					if (forFriend && TellPlacedByPlayer(ref, {}) == PlacedByPlayer::Do::kWait) {
						placedUnbound.push_back({ ref.GetHandle(), Clock::now() });
					}
					if (const auto events = source()) {
						RE::Workshop::ItemPlacedEvent event{ RE::NiPointer<RE::TESObjectREFR>{ &bench }, RE::NiPointer<RE::TESObjectREFR>{ &ref } };
						events->Notify(event);
					} else {
						log += "(no event source)";
					}
					break;
				}
			}
		};

		// Finishes a piece of ours at the workbench with the engine's steps; what ran. a_forFriend: a friend built it.
		std::string FinishPiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, bool a_forFriend)
		{
			// With our own workshop mode open, what it holds before and after the finish (said once per finish): the host's ghost
			// must come out of a friend's build as it went in (the same piece, still new, still placeable where it stood).
			const bool menu = OpenMenus::Open(OpenMenus::Menu::kWorkshop);
			const auto before = PlacementNow();
			std::size_t done = 0;
			FinishEngine engine{ a_ref, a_bench, a_forFriend };
			{
				NewItemScope newItem;  // a new piece: its scripts started, its loaded event sent, its power's initial state set
				done = SharedWorkshop::Finish(engine);
			}
			finishSteps += static_cast<std::uint32_t>(done);
			++finishedHere;
			if (menu) {
				const auto after = PlacementNow();
				const bool same = after.handle == before.handle && after.newItem == before.newItem && after.editing == before.editing && after.canPlace == before.canPlace;
				REX::INFO("WorkshopSync: {:08X} finished while our workshop mode is open: its placement item {} (handle {:08X} -> {:08X}, newItem {} -> {}, editing {} -> {}, canPlace {} -> {})",
					a_ref.GetFormID(), same ? "unchanged" : "CHANGED", before.handle, after.handle, before.newItem, after.newItem, before.editing, after.editing, before.canPlace,
					after.canPlace);
			}
			return engine.log;
		}

		// The radiator half of the engine's wiring, for one end of a new wire: an end that radiates power (a pylon, a conduit) and
		// takes none itself gets PowerUtils::UpdateMovingWirelessItem, which connects the receivers in its range it doesn't reach
		// yet (a light placed under a pylon that stood on an unpowered grid isn't always connected when it is placed; the
		// engine's own wiring connects it then). A receiver end, or one that radiates nothing, is left alone (GathersReceivers).
		// What was done, for the log ("" when nothing). The caller has the bench set as workshop mode's current one.
		std::string GatherAtRadiator(RE::TESObjectREFR& a_end, RE::Workshop::ExtraData& a_data)
		{
			using update_t = void (*)(RE::TESObjectREFR&, RE::Workshop::ExtraData&);
			static REL::Relocation<update_t> update{ UPDATE_MOVING_WIRELESS };
			const auto                       values = RE::ActorValue::GetSingleton();
			const auto                       radiation = values && values->powerRadation ? a_end.GetActorValue(*values->powerRadation) : 0.0f;
			if (radiation <= 0.0f) {
				return {};
			}
			const bool receiver = RE::PowerUtils::ItemIsPowerReceiver(&a_end);
			if (!SharedWorkshop::GathersReceivers(radiation > 0.0f, receiver)) {
				return std::format("{:08X}(radiates {:.0f}, a receiver: left)", a_end.GetFormID(), radiation);
			}
			update(a_end, a_data);
			return std::format("{:08X}(radiates {:.0f}: its receivers gathered)", a_end.GetFormID(), radiation);
		}

		// The wire given its shape between its two ends by the workshop's own shaping (SHAPE_WIRE, +38DB50), with no context
		// (the path the engine's code allows: its placement check skipped) and node 0 at both ends, as ConnectSpline is given.
		// The argument order is PlaceCurrentReference's (+399465): the wire, then the end it was strung to, then the first.
		// Whether the workshop's own check (+38CED0) passed it; it is shaped either way.
		bool ShapeBetweenEnds(RE::TESObjectREFR& a_wire, RE::TESObjectREFR& a_from, RE::TESObjectREFR& a_to)
		{
			using shape_t = bool (*)(void*, RE::TESObjectREFR*, RE::TESObjectREFR*, std::uint32_t, RE::TESObjectREFR*, std::uint32_t);
			static REL::Relocation<shape_t> shape{ SHAPE_WIRE };
			// The check leaves its verdict in the byte that says whether what our player holds may be put down (+38CED0, 2195059,
			// writes +30F6EE6): theirs is put back, or a piece in a bad place could be put down on this wire's word.
			static REL::Relocation<std::uint8_t*> canPlace{ CAN_PLACE };
			const auto                            theirs = *canPlace;
			if (a_wire.extraList) {
				// The shaping names no thickness: without one first, the wire is drawn far too thick (WIRE_THICKNESS).
				float thickness = SharedWorkshop::WIRE_THICKNESS;
				float slack = 0.0f;  // the shaping sets it from the length
				a_wire.extraList->SetBendableSplineInfo(&thickness, &slack);
			}
			const bool                            passed = shape(nullptr, &a_wire, &a_to, 0, &a_from, 0);
			*canPlace = theirs;
			return passed;
		}

		// A wire between two of our pieces, strung with SharedWorkshop::StringWire's steps: as wswire strings one (SplineUtils::
		// ConnectSpline, the workshop's shaping, Workshop::ExtraData::AddConnection, the bench link, the spline rebuilt), plus the radiator ends'
		// receivers gathered, the wire static, the bench's totals and the placed event. Nothing after the connection decides an
		// end's power again (SharedWorkshop.h, WireStep). The engine's own wiring (Workshop::PlaceCurrentReference) runs
		// PowerUtils::UpdateMovingWirelessItem on both ends after AddConnection, but inside workshop mode; this path runs outside
		// it, where on a receiver end the call unpowers the light (the first version made it on both ends, and on the rig the
		// light the friend wired went dark: out of the grid's powered set, PowerOff fired, the wired edge kept). So it runs on
		// radiator ends only (kRadiatorWireless, GatherAtRadiator), never on a receiver. Its shape is reported once drawn (the
		// moved-wire check), as a moved piece's wires are.
		struct WireEngine
		{
			RE::TESObjectREFR&       from;
			RE::TESObjectREFR&       to;
			RE::TESObjectREFR&       bench;
			RE::TESObjectREFR&       wire;
			RE::Workshop::ExtraData& data;
			std::string              log;

			BenchScope Bench() { return BenchScope{ bench }; }

			void Do(SharedWorkshop::WireStep a_step)
			{
				using add_t = void (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&, RE::TESObjectREFR&, RE::TESObjectREFR*);
				using ref_t = void (*)(RE::TESObjectREFR&);
				using link_t = void (*)(RE::TESObjectREFR&, bool, RE::TESObjectREFR*);
				using source_t = RE::BSTEventSource<RE::Workshop::ItemPlacedEvent>* (*)();
				static REL::Relocation<add_t>    addConnection{ ADD_CONNECTION };
				static REL::Relocation<ref_t>    makeStatic{ MAKE_REFERENCE_STATIC };
				static REL::Relocation<link_t>   link{ SET_IS_WORKSHOP_ITEM };
				static REL::Relocation<source_t> source{ PLACED_EVENT_SOURCE };
				log += std::format("{}{}", log.empty() ? "" : " ", SharedWorkshop::Name(a_step));
				switch (a_step) {
				case SharedWorkshop::WireStep::kLink:
					link(wire, true, &bench);  // as the engine's wiring links a wire: the bench link and the location's special ref
					break;
				case SharedWorkshop::WireStep::kSpline:
					RE::SplineUtils::ConnectSpline(&from, 0, &to, 0, &wire);
					break;
				case SharedWorkshop::WireStep::kShape:
					if (!ShapeBetweenEnds(wire, from, to)) {
						log += "(shaped; the workshop's wire check says no)";
					}
					break;
				case SharedWorkshop::WireStep::kConnect:
					addConnection(&data, from, to, &wire);  // the grids merged and evaluated: the ends' power decided here
					break;
				case SharedWorkshop::WireStep::kRadiatorWireless:
					for (const auto end : { &from, &to }) {
						if (const auto done = GatherAtRadiator(*end, data); !done.empty()) {
							log += std::format("({})", done);
						}
					}
					break;
				case SharedWorkshop::WireStep::kCount:
					// Counted in the budget once its spline is drawn (CountWiresLater): the engine counts a placed wire's drawn 3D, and
					// ours has none yet (a count of 0 now, the real count off at a later scrap, would drift the budget down).
					wiresToCount.push_back({ wire.GetHandle(), bench.GetFormID(), Clock::now() });
					break;
				case SharedWorkshop::WireStep::kRebuild:
					if (const auto tasks = RE::TaskQueueInterface::GetSingleton()) {
						tasks->QueueRebuildBendableSpline(wire, false, nullptr);
					}
					break;
				case SharedWorkshop::WireStep::kStatic:
					makeStatic(wire);
					break;
				case SharedWorkshop::WireStep::kResources:
					RecountBench(bench);
					break;
				case SharedWorkshop::WireStep::kEvent:
					if (const auto events = source()) {
						RE::Workshop::ItemPlacedEvent event{ RE::NiPointer<RE::TESObjectREFR>{ &bench }, RE::NiPointer<RE::TESObjectREFR>{ &wire } };
						events->Notify(event);
					} else {
						log += "(no event source)";
					}
					break;
				case SharedWorkshop::WireStep::kEndWireless:
					break;  // never in WIRE_STEPS: it would undo the power the connection gave the ends
				}
			}
		};

		RE::TESObjectREFR* MakeWire(RE::TESObjectREFR& a_from, RE::TESObjectREFR& a_to, RE::TESObjectREFR& a_bench)
		{
			const auto data = WorkshopDataOf(&a_bench);
			const auto spline = RE::TESForm::GetFormByID<RE::TESBoundObject>(WIRE_BASE);
			const auto cell = a_from.GetParentCell();
			if (!data || !spline || !cell) {
				return nullptr;
			}
			RE::NEW_REFR_DATA place;
			place.location = a_from.data.location;
			place.direction = a_from.data.angle;
			place.object = spline;
			place.interior = cell->IsInterior() ? cell : nullptr;
			place.world = cell->IsInterior() ? nullptr : cell->worldSpace;
			place.clearStillLoadingFlag = true;
			const auto handle = EngineRefs::CreateReferenceAtLocation(place);
			const auto wire = handle.get();
			if (!wire) {
				return nullptr;
			}
			{
				NewItemScope newItem;  // a new piece for MakeReferenceStatic
				WireEngine   engine{ a_from, a_to, a_bench, *wire, *data, {} };
				SharedWorkshop::StringWire(engine);  // the bench set as workshop mode's current one for every step
				REX::INFO("WorkshopSync: wire {:08X} strung from {:08X} to {:08X} at workbench {:08X}: {}", wire->GetFormID(), a_from.GetFormID(), a_to.GetFormID(),
					a_bench.GetFormID(), engine.log);
			}
			CheckWiresLater(&a_from, &a_bench);  // reported again with its shape once drawn
			++wiresMadeHere;
			return wire.get();
		}

		// Whether a wire can end on this piece, read as the engine's wire filter reads it (SharedWorkshop::TakesWire).
		bool TakesWire(const RE::TESObjectREFR& a_ref)
		{
			static REL::Relocation<RE::BGSKeyword**> keyword{ POWER_KEYWORD };
			const auto                               values = RE::ActorValue::GetSingleton();
			const auto                               info = values ? values->workshopPowerConnection : nullptr;
			const float                              connection = info ? a_ref.GetActorValue(*info) : 0.0f;
			return SharedWorkshop::TakesWire(connection, *keyword && static_cast<const RE::IKeywordFormBase&>(a_ref).HasKeyword(*keyword));
		}

		// A friend's wire the host's game refused or failed to string, said with what the host's game found (#590: a guest's
		// generator-to-beacon wire, strung once, then asked seven times more and refused as wired already; what the guest's
		// game showed of the first wire is what the next log has to tell). Each end as it stands here; for one wired already,
		// what joins the two on our grids (SharedWorkshop::Joining, WhatJoins). A standing, drawn wire of ours between them is
		// reported again (ReportsAgain): a friend's game that strings a second wire shows none, and a copy it lost or never
		// drew comes back so (an ordinary placed report: one it holds already stays as it is). The first few are said.
		constexpr std::uint32_t MAX_WIRE_REFUSALS_SAID = 32;
		std::uint32_t           wireRefusalsSaid = 0;
		std::uint32_t           wiresReportedAgain = 0;  // our wires reported again for a friend's second wire

		std::string WireEndText(std::uint32_t a_id, const RE::TESObjectREFR* a_bench)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			if (!ref) {
				return std::format("{:08X}(no reference here)", a_id);
			}
			const auto base = ref->GetObjectReference();
			const auto bench = BenchOf(*ref);
			return std::format("{:08X}(base {:08X}{}{}{}, workbench {:08X}{}, takes a wire {}, 3D {})", a_id, base ? base->GetFormID() : 0, ref->IsDeleted() ? ", deleted" : "",
				ref->IsDisabled() ? ", switched off" : "", IsCopy(ref) ? ", a copy" : "", bench ? bench->GetFormID() : 0, bench && bench != a_bench ? " (not the request's)" : "",
				TakesWire(*ref) ? "yes" : "no", ref->Get3D() ? "yes" : "no");
		}

		void SayWireRefused(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why)
		{
			if (a_request.op != Protocol::WorkshopRequestOp::kWire) {
				return;
			}
			const auto  bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			std::string joins;
			std::size_t again = 0;
			if (a_why == Protocol::WorkshopAnswer::Why::kAlreadyWired && bench) {
				for (const auto connector : SharedWorkshop::Joining(GridsOf(bench), a_request.wireFrom, a_request.wireTo)) {
					const auto ref = connector != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(connector) : nullptr;
					const bool wire = ref && IsWire(ref->GetObjectReference());
					const auto what = SharedWorkshop::WhatJoins(connector, ref != nullptr, ref && (ref->IsDeleted() || ref->IsDisabled()), wire, ref && IsCopy(ref),
						wire && WireShapeOf(*ref).has_value());
					const bool sentAgain = SharedWorkshop::ReportsAgain(what) && ReportRef(ref, bench, Protocol::WorkshopOp::kPlaced);
					again += sentAgain ? 1 : 0;
					joins += std::format("{}{:08X} ({}{})", joins.empty() ? "" : ", ", connector, SharedWorkshop::Name(what), sentAgain ? ", reported again" : "");
				}
				wiresReportedAgain += static_cast<std::uint32_t>(again);
			}
			if (wireRefusalsSaid >= MAX_WIRE_REFUSALS_SAID) {
				return;
			}
			++wireRefusalsSaid;
			REX::INFO("WorkshopSync: player {}'s wire (request {}) at workbench {:08X} not strung ({}): from {} to {}{}{}", a_request.playerId, a_request.seq, a_request.workshop,
				Protocol::Name(a_why), WireEndText(a_request.wireFrom, bench), WireEndText(a_request.wireTo, bench),
				a_why == Protocol::WorkshopAnswer::Why::kAlreadyWired ? "; our grids join them by: " : "",
				a_why == Protocol::WorkshopAnswer::Why::kAlreadyWired ? (joins.empty() ? std::string{ "nothing (read again: joined no more)" } : joins) : std::string{});
		}

		// What the host's game finds of a request (SharedWorkshop::Refusal looks in this order).
		// Whether the friend who asks isn't at the workbench's settlement (SharedWorkshop::AskerNear): where their game last said
		// they are, in the workbench's own cell (an interior) or worldspace. A bench we can't place isn't judged here (the other
		// refusals have it: unknown, not loaded). Said once per player.
		bool AskerAway(const Protocol::WorkshopRequest& a_request, const RE::TESObjectREFR* a_bench)
		{
			if (a_request.playerId == 0 || !a_bench || !a_bench->parentCell) {  // (0: our own console's, a dev path: our player asks)
				return false;
			}
			std::string why;
			auto        at = std::optional<RE::NiPoint3>{};
			if (WaitingServed::Waited(a_request)) {
				// Asked while we were away: where they stood then (they may be anywhere by now, or have left).
				const auto cell = a_bench->parentCell;
				const auto then = WaitingServed::AskedFrom(a_request, cell->IsInterior() ? cell->GetFormID() : 0, cell->worldSpace ? cell->worldSpace->GetFormID() : 0);
				if (then) {
					at = RE::NiPoint3{ (*then)[0], (*then)[1], (*then)[2] };
				} else {
					why = "somewhere else as they asked";
				}
			} else {
				at = RemotePlayers::PositionIn(a_request.playerId, a_bench->parentCell, &why);
			}
			const auto& bench = a_bench->data.location;
			const auto  asker = at ? std::optional{ std::array{ at->x, at->y, at->z } } : std::nullopt;
			if (SharedWorkshop::AskerNear(asker, { bench.x, bench.y, bench.z })) {
				return false;
			}
			if (awayTold.size() < 64 && awayTold.insert(a_request.playerId).second) {
				REX::WARN("WorkshopSync: player {}'s {} at workbench {:08X} refused: they are not at that settlement ({}); their requests from away are refused (said once per player)",
					a_request.playerId, Protocol::OpName(a_request.op), a_request.workshop,
					at ? std::format("{:.0f} units from it", std::sqrt((at->x - bench.x) * (at->x - bench.x) + (at->y - bench.y) * (at->y - bench.y) + (at->z - bench.z) * (at->z - bench.z))) : why);
			}
			return true;
		}

		// Whether the workbench's settlement has spent its build budget (SharedWorkshop::BudgetFull), by its own totals: loaded
		// from the bench for the look, and put back after (BudgetScope).
		bool BudgetSpent(RE::TESObjectREFR& a_bench)
		{
			static REL::Relocation<std::uint32_t*> triangles{ BUDGET_TRIANGLES };
			static REL::Relocation<std::uint32_t*> draws{ BUDGET_DRAWS };
			static REL::Relocation<std::uint32_t*> maxTriangles{ BUDGET_MAX_TRIANGLES };
			static REL::Relocation<std::uint32_t*> maxDraws{ BUDGET_MAX_DRAWS };
			static REL::Relocation<float (*)()>    spent{ BUDGET_SPENT };
			BudgetScope scope{ a_bench };
			if (!SharedWorkshop::BudgetFull(*triangles, *draws, *maxTriangles, *maxDraws)) {
				return false;
			}
			// Full by the numbers: the game's own answer decides, so a host whose mod lifts the limit there lifts it for friends too.
			const auto share = spent();
			REX::INFO("WorkshopSync: the build budget at workbench {:08X} is full: triangles {} of {}, draws {} of {}; the game's own bar reads {:.2f}{}", a_bench.GetFormID(), *triangles,
				*maxTriangles, *draws, *maxDraws, share, share < 1.0f ? ", so more may be built" : "");
			return share >= 1.0f;
		}

		// A friend's scrap or store of a piece the settlement came with that is loose here: linked in the friend's game when they
		// moved it, and here not (the move was refused by an older version, or came before this game's world).
		UnlinkedPiece::Take LooseTarget(RE::TESObjectREFR& a_target, RE::TESObjectREFR* a_bench)
		{
			if (!a_bench || &a_target == a_bench || !IsWorkbenchAnchor(a_bench) || !Protocol::IsShareableRef(a_target.GetFormID()) || IsCopy(&a_target) || Blocked(a_target) ||
				IsWorkbenchAnchor(&a_target)) {
				return UnlinkedPiece::Take::kRefuse;
			}
			return JudgePiece(a_target, *a_bench, 0).take;
		}

		// Whether the piece is that workbench's: linked to it, or linked to none and one we reported built there that still stands.
		// Pieces built at The Castle stood with no link within seconds (issue 1458), and a friend's every edit of them was
		// refused as no piece of ours. Tied back as the edit is served (LinkLoose).
		bool AtBench(const RE::TESObjectREFR& a_ref, const RE::TESObjectREFR& a_bench)
		{
			if (const auto linked = BenchOf(a_ref)) {
				return linked == &a_bench;
			}
			return Protocol::IsRuntimeRef(a_ref.GetFormID()) &&
			       compare.BenchTold(a_ref.GetFormID(), const_cast<RE::TESObjectREFR&>(a_ref).GetHandle().get_handle(), BaseIdOf(a_ref)) == a_bench.GetFormID();
		}

		SharedWorkshop::Facts FactsOf(const Protocol::WorkshopRequest& a_request)
		{
			SharedWorkshop::Facts facts;
			const auto            bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			facts.benchKnown = IsWorkbenchAnchor(bench);
			facts.hostOwned = facts.benchKnown && HostsBench(bench);
			facts.benchOpened = facts.benchKnown && WorkshopDataOf(bench) != nullptr;  // made by the engine when the workshop is first opened; saved with the bench
			facts.inWorkshopMode = OpenMenus::Open(OpenMenus::Menu::kWorkshop);
			Protocol::WorkshopItem spot;
			spot.workshop = a_request.workshop;
			if (a_request.op == Protocol::WorkshopRequestOp::kWire) {
				const auto from = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.wireFrom);
				const auto to = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.wireTo);
				facts.endsKnown = from && to && !from->IsDeleted() && !to->IsDeleted() && !from->IsDisabled() && !to->IsDisabled();
				facts.endsAtBench = facts.endsKnown && bench && AtBench(*from, *bench) && AtBench(*to, *bench) && !IsWire(from->GetObjectReference()) &&
				                    !IsWire(to->GetObjectReference()) && !IsCopy(from) && !IsCopy(to) && from != to;
				// The vanilla rules workshop mode's own wiring keeps (its wire filter): both ends take a wire, and no wire joins them
				// yet. Read again when the wire is made: two requests for one wire both pass here before either is strung.
				facts.endsTakeWire = facts.endsAtBench && TakesWire(*from) && TakesWire(*to);
				facts.alreadyWired = facts.endsAtBench && SharedWorkshop::Joined(GridsOf(bench), from->GetFormID(), to->GetFormID());
				facts.targetHeld = facts.endsKnown && (InHostsHands(*from) || InHostsHands(*to));
				if (facts.endsKnown) {
					spot.position[0] = from->data.location.x;
					spot.position[1] = from->data.location.y;
					spot.position[2] = from->data.location.z;
				}
			} else if (a_request.op == Protocol::WorkshopRequestOp::kScrap) {
				const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
				facts.editAllowed = WaitingServed::MayEdit(a_request, EditAllowed());
				// Workshop mode open here at another workbench: the engine's scrap would fill its build list from this one (Refusal).
				facts.otherBenchOpen = facts.inWorkshopMode && OpenBench() != 0 && OpenBench() != a_request.workshop;
				facts.targetKnown = target && !target->IsDeleted() && !target->IsDisabled();
				// One of this workbench's own pieces: linked to it, not a copy of a friend's (the friend's game scraps those), not the
				// workbench itself (never a piece: ReportRef), a wire is one (the engine's scrap has branches for it; the friend's key asks at once,
				// it has no recipe for the engine's test or confirmation).
				facts.targetAtBench = facts.targetKnown && bench && target != bench && AtBench(*target, *bench) && !IsCopy(target) && !IsWorkbenchAnchor(target);  // a wire too: linked to the bench as a piece is
				// ...or loose here and one the rule lets in: linked as it is served (LinkLoose).
				const auto loose = facts.targetKnown && !facts.targetAtBench ? LooseTarget(*target, bench) : UnlinkedPiece::Take::kRefuse;
				facts.targetAtBench = facts.targetAtBench || loose == UnlinkedPiece::Take::kTakeIn || loose == UnlinkedPiece::Take::kWait;
				// The engine's own scrap test, as the friend's key ran it on the copy (WorkshopCanScrapRef with false, the Scrap key's
				// flag): a settler or a companion assigned here is linked to the bench like a piece, and only a crafted or mistranslated
				// request names one, so no actor passes but a turret, whatever the test says.
				facts.targetScrappable = facts.targetAtBench && !NoTurretActor(*target) && (IsWire(target->GetObjectReference()) || CanScrap(*target));
				facts.targetLoaded = facts.targetKnown && target->Get3D() != nullptr && loose != UnlinkedPiece::Take::kWait;
				facts.targetHeld = facts.targetKnown && InHostsHands(*target);
				if (facts.targetKnown) {
					spot.position[0] = target->data.location.x;
					spot.position[1] = target->data.location.y;
					spot.position[2] = target->data.location.z;
				}
			} else if (a_request.op == Protocol::WorkshopRequestOp::kStore) {
				const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
				facts.editAllowed = WaitingServed::MayEdit(a_request, EditAllowed());
				// As for a scrap: workshop mode open here at another workbench, the engine's store would fill its build list from this one.
				facts.otherBenchOpen = facts.inWorkshopMode && OpenBench() != 0 && OpenBench() != a_request.workshop;
				facts.targetKnown = target && !target->IsDeleted() && !target->IsDisabled();
				facts.targetAtBench = facts.targetKnown && bench && target != bench && AtBench(*target, *bench) && !IsCopy(target) && !Blocked(*target) && !IsWorkbenchAnchor(target);  // a wire too
				const auto loose = facts.targetKnown && !facts.targetAtBench ? LooseTarget(*target, bench) : UnlinkedPiece::Take::kRefuse;
				facts.targetAtBench = facts.targetAtBench || loose == UnlinkedPiece::Take::kTakeIn || loose == UnlinkedPiece::Take::kWait;
				// What the engine's own Store refuses (its test on the piece, Workshop::CanStoreRef: a settler or a companion linked to the
				// bench), a request never does to it; and no actor but a turret, whatever the test says. The settlement's own pieces (the ones
				// the game's data placed, linked to this workbench: a crop, a bed, a pump) pass it as a built piece does, and a friend's
				// request names one by its form id, which is our own reference (phase 2j).
				facts.targetStorable = facts.targetAtBench && !NoTurretActor(*target) && (IsWire(target->GetObjectReference()) || EngineCanStore(*target));
				facts.targetLoaded = facts.targetKnown && target->Get3D() != nullptr && loose != UnlinkedPiece::Take::kWait;  // FinishDestroyItem takes a piece off the grids only with its 3D in
				facts.targetHeld = facts.targetKnown && InHostsHands(*target);
				if (facts.targetKnown) {
					spot.position[0] = target->data.location.x;
					spot.position[1] = target->data.location.y;
					spot.position[2] = target->data.location.z;
				}
			} else if (a_request.op == Protocol::WorkshopRequestOp::kMove) {
				// (SharedMove) The target as a store's is: one of this workbench's own pieces, no copy, no wire, not the workbench.
				// What a move asks besides is MoveFactsOf's.
				const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
				facts.editAllowed = WaitingServed::MayEdit(a_request, EditAllowed());
				facts.otherBenchOpen = facts.inWorkshopMode && OpenBench() != 0 && OpenBench() != a_request.workshop;
				facts.targetKnown = target && !target->IsDeleted() && !target->IsDisabled();
				facts.targetAtBench = facts.targetKnown && bench && target != bench && AtBench(*target, *bench) && !IsCopy(target) && !Blocked(*target) && !IsWorkbenchAnchor(target) &&
				                      !IsWire(target->GetObjectReference());
				facts.targetLoaded = facts.targetKnown && target->Get3D() != nullptr;
				facts.targetHeld = facts.targetKnown && InHostsHands(*target);
				if (facts.targetKnown) {
					spot.position[0] = target->data.location.x;
					spot.position[1] = target->data.location.y;
					spot.position[2] = target->data.location.z;
				}
			} else {
				const auto base = RE::TESForm::GetFormByID<RE::TESBoundObject>(a_request.base);
				facts.objectKnown = base != nullptr;
				facts.buildable = base && Buildable(base) && WorkshopApply::Shared(true, Equipment::IsPowerArmorFrame(base)) && (!base->As<RE::TESNPC>() || IsTurretBase(a_request.base));
				std::copy(a_request.position.begin(), a_request.position.end(), spot.position);
				facts.inReach = InReach(spot);
			}
			facts.benchLoaded = facts.benchKnown && SpotLoaded(spot);
			facts.askerAway = facts.hostOwned && facts.benchLoaded && AskerAway(a_request, bench);
			// A build past the settlement's budget: workshop mode builds nothing more there (the friend's own budget counts no copy of ours).
			facts.budgetFull = a_request.op == Protocol::WorkshopRequestOp::kBuild && facts.hostOwned && facts.benchLoaded && facts.benchOpened && !facts.askerAway &&
			                   facts.buildable && facts.inReach && BudgetSpent(*bench);
			return facts;
		}

		// The engine's own scrap of our piece (Workshop::ScrapReference, 1.11.240: it disables the piece, takes it off the
		// workbench's grids and destroys the wires strung to it, clears its snaps and stacked children, puts the yield in the
		// workbench, unlinks it, recounts the bench, takes it out of the budget, notifies ItemDestroyedEvent and deletes it), as
		// SharedWorkshop::SCRAP_STEPS has it: inside the bench scope (the yield's container, the grids and the recount are
		// workshop mode's current workbench's) and the budget scope (Budget::RemoveObject writes the running totals to the
		// bench), with a null rewards pointer (the engine works the yield out from the piece's recipe, as workshop mode's own
		// scrap does: half its components, floored, more with Scrapper, from this game's perks). Its destroyed events run our
		// DestroyedSink inside the call: the piece and its wires are reported scrapped, so the friends' copies go. What ran.
		std::string ScrapPiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench)
		{
			static REL::Relocation<ScrapFn> scrap{ SCRAP_REFERENCE };
			const auto                      player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->parentCell) {
				return "(no player cell)";
			}
			Gifts::ContainerGoing(a_ref.GetFormID());  // our copies of the gifts in it leave it first: none goes into the yield
			const HighlightOff highlightOff{ a_ref };
			std::string log;
			{
				BenchScope bench{ a_bench };
				log += SharedWorkshop::Name(SharedWorkshop::ScrapStep::kBench);
				BudgetScope totals{ a_bench };
				log += std::format(" {}", SharedWorkshop::Name(SharedWorkshop::ScrapStep::kBudget));
				RE::Workshop::ContextData        context{ player };
				RE::NiPointer<RE::TESObjectREFR> target{ &a_ref };
				scrap(context, target, nullptr);
				log += std::format(" {}", SharedWorkshop::Name(SharedWorkshop::ScrapStep::kScrap));
			}
			gridNamedFrame = ~0ull;  // the grids changed
			++scrapsServed;
			return log;
		}

		// A wire strung between two of our pieces, as the grid work of a move remembers it.
		struct StrungWire
		{
			RE::NiPointer<RE::TESObjectREFR> wire;
			RE::NiPointer<RE::TESObjectREFR> from;
			RE::NiPointer<RE::TESObjectREFR> to;
		};

		// The engine's grab, for a piece on a grid or with wires: each wire strung to it taken off its ends, the grids and the budget
		// (its ends remembered, the wire kept, still a reference), then the piece itself off the grids, which takes every edge of it
		// with it. Not Unbuild on the piece: that unlinks it from its workbench. The wires, for PowerOn.
		std::vector<StrungWire> PowerOff(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench)
		{
			using remove_t = void (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&);
			static REL::Relocation<remove_t> removeItem{ REMOVE_GRID_ITEM };
			std::vector<StrungWire>          strung;
			for (auto& wire : WiresOf(a_ref)) {
				auto ends = EndsOf(*wire);
				if (ends.size() == 2) {
					strung.push_back({ wire, ends[0], ends[1] });
				}
				RemoveWireFromGrids(*wire);
				Unbuild(*wire, &a_bench, true);
			}
			for (const auto other : PowerBenches()) {
				if (GridsName(other, a_ref.GetFormID())) {
					removeItem(WorkshopDataOf(other), a_ref);
				}
			}
			gridNamedFrame = ~0ull;
			return strung;
		}

		// The drop: the piece on the grid again (its wireless links read where it stands now), then each wire strung as the host strings
		// a friend\x27s (SharedWorkshop::StringWire), the same wire reference: its copies keep their key and are redrawn. False when the
		// workbench has no workshop data (nothing is put back).
		bool PowerOn(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, const std::vector<StrungWire>& a_strung)
		{
			using add_t = void (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&);
			static REL::Relocation<add_t> addItem{ EXTRA_ADD_ITEM };
			const auto                    data = WorkshopDataOf(&a_bench);
			if (!data) {
				return false;
			}
			addItem(data, a_ref);
			for (const auto& wire : a_strung) {
				WireEngine engine{ *wire.from, *wire.to, a_bench, *wire.wire, *data, {} };
				SharedWorkshop::StringWire(engine);
			}
			if (!a_strung.empty()) {
				CheckWiresLater(&a_ref, &a_bench);
			}
			gridNamedFrame = ~0ull;
			return true;
		}

		// A wire of ours removed for a friend (a scrap or a store of it): what the engine's scrap does to a wire that goes with a
		// piece, one call per step as the dev scrap does it, with the bench and budget scopes set: told to the workbench's scripts
		// and reported scrapped (our DestroyedSink: the friends' copies go), taken off its ends' power links and the grids, out of
		// the budget, unlinked, switched off and deleted, the bench counted again. The engine's own scrap test refuses every wire
		// (no recipe makes one), and its yield reads a recipe, so ScrapReference is not asked to do it. What ran.
		std::string RemoveWire(RE::TESObjectREFR& a_wire, RE::TESObjectREFR& a_bench)
		{
			const RE::NiPointer<RE::TESObjectREFR> held{ &a_wire };
			const HighlightOff                     highlightOff{ a_wire };
			std::string                            log;
			{
				// Its destroyed event (below) leaves a wire not counted yet to its Unbuild (kSkip): never added, never taken out.
				struct Removing
				{
					const RE::TESObjectREFR* before;
					~Removing() { removingOurs = before; }
				} const removing{ std::exchange(removingOurs, &a_wire) };
				BenchScope bench{ a_bench };
				log += SharedWorkshop::Name(SharedWorkshop::ScrapStep::kBench);
				BudgetScope totals{ a_bench };
				log += std::format(" {}", SharedWorkshop::Name(SharedWorkshop::ScrapStep::kBudget));
				const auto ends = EndsOf(a_wire);
				NotifyDestroyed(&a_bench, a_wire);
				if (ends.size() == 2) {
					// Taking the wire off the grids by itself leaves its edge there (the rig: the grid kept naming the deleted wire as a
					// connector). Taking an end off the grids takes every edge of it: the end's other wires are strung again after, as in a move.
					auto strung = PowerOff(*ends[0], a_bench);
					std::erase_if(strung, [&](const StrungWire& a_one) { return a_one.wire.get() == &a_wire; });
					a_wire.Disable();
					a_wire.SetDelete(true);
					PowerOn(*ends[0], a_bench, strung);
					log += std::format(" wire(its end {:08X} off the grids and back with {} other wires)", ends[0]->GetFormID(), strung.size());
				} else {
					RemoveWireFromGrids(a_wire);
					Unbuild(a_wire, &a_bench, true);
					a_wire.Disable();
					a_wire.SetDelete(true);
					log += " wire(no two ends)";
				}
				RecountBench(a_bench);
			}
			gridNamedFrame = ~0ull;
			++scrapsServed;
			return log;
		}

		// The piece an edit is served on, let through though it is loose here (LooseTarget, AtBench): linked first, so the engine
		// finds it as it finds every piece of the workbench's.
		void LinkLoose(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench)
		{
			if (!BenchOf(a_ref) && !IsWire(a_ref.GetObjectReference())) {
				LinkToBench(a_ref, a_bench);
			}
		}

		// A friend's scrap of one of our pieces: checked again now (the piece may have gone, or be in the host's hands since the
		// request came), then the engine's own scrap of it, and answered with the piece's id (what the friend's copy is of).
		void ServeScrap(const Protocol::WorkshopRequest& a_request)
		{
			const ServingScope serving;
			const auto facts = FactsOf(a_request);
			if (const auto why = SharedWorkshop::Refusal(a_request.op, facts)) {
				Answer(a_request, *why, 0);
				return;
			}
			const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			if (!target || !bench) {
				Answer(a_request, Protocol::WorkshopAnswer::Why::kNoSuchPiece, 0);
				return;
			}
			const auto base = target->GetObjectReference();
			Trace::Mark(Trace::MarkId::kWsServe, a_request.target, a_request.op);
			LinkLoose(*target, *bench);
			const auto steps = IsWire(base) ? RemoveWire(*target, *bench) : ScrapPiece(*target, *bench);
			const bool gone = target->IsDisabled() || target->IsDeleted();
			REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X} scrapped for player {}'s request {}: {}{}", a_request.target, base ? base->GetFormID() : 0, a_request.workshop,
				a_request.playerId, a_request.seq, steps, gone ? "" : " (the engine left it standing)");
			Answer(a_request, gone ? Protocol::WorkshopAnswer::Why::kApplied : Protocol::WorkshopAnswer::Why::kFailed, gone ? a_request.target : 0);
		}

		// How many of this base the workbench's stored list holds (what the build menu shows as stored, placed again free).
		std::uint32_t StoredCount(const RE::TESObjectREFR& a_bench, std::uint32_t a_base)
		{
			const auto data = WorkshopDataOf(&a_bench);
			if (!data || a_base == 0) {
				return 0;
			}
			std::uint32_t count = 0;
			for (const auto entry : data->deletedItems) {
				if (entry && entry->formID == a_base) {
					count += entry->count;
				}
			}
			return count;
		}

		// The engine's own store of our piece (Workshop::DestroyItem with its store flag, 1.11.240: it adds the piece's base to the
		// current workbench's stored list, takes the piece off the grids and destroys the wires strung to it, puts a container's
		// contents in the workbench, unlinks it, recounts the bench, notifies ItemDestroyedEvent, takes it out of the budget and
		// deletes it), as SharedWorkshop::STORE_STEPS has it: inside the bench scope (the stored list, the grids and the recount
		// are workshop mode's current workbench's) and the budget scope, quiet (the sound is the friend's). Its destroyed events
		// run our DestroyedSink inside the call: the piece and its wires are reported scrapped, so the friends' copies go. Before
		// it, as the engine's own store does before the same call: a terminal's holotape is taken out and given to our player
		// (FIND_AND_REMOVE_HOLOTAPE; nothing for any other piece), or it would be deleted with the terminal. What ran.
		std::string StorePiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench)
		{
			using EjectFn = void (*)(RE::TESObjectREFR&);
			static REL::Relocation<DestroyFn> destroy{ DESTROY_ITEM };
			static REL::Relocation<EjectFn>   ejectHolotape{ FIND_AND_REMOVE_HOLOTAPE };
			const auto                        player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->parentCell) {
				return "(no player cell)";
			}
			Gifts::ContainerGoing(a_ref.GetFormID());  // our copies of the gifts in it leave it first
			std::string log;
			{
				BenchScope bench{ a_bench };
				log += SharedWorkshop::Name(SharedWorkshop::StoreStep::kBench);
				BudgetScope totals{ a_bench };
				log += std::format(" {}", SharedWorkshop::Name(SharedWorkshop::StoreStep::kBudget));
				RE::Workshop::ContextData        context{ player };
				RE::NiPointer<RE::TESObjectREFR> target{ &a_ref };  // held across both calls
				ejectHolotape(a_ref);
				const HighlightOff highlightOff{ a_ref };  // the engine's own store does it in the box's Yes, not in the call below
				log += std::format(" {}", SharedWorkshop::Name(SharedWorkshop::StoreStep::kHolotape));
				destroy(context, target, true, false, true);
				log += std::format(" {}", SharedWorkshop::Name(SharedWorkshop::StoreStep::kStore));
			}
			gridNamedFrame = ~0ull;  // the grids changed
			++storesServed;
			return log;
		}

		// A friend's store of one of our pieces: checked again now (the piece may have gone, or be in the host's hands since the
		// request came; the engine's own store test asked of it), then the engine's own store of it, and answered with the piece's
		// id (what the friend's copy is of). Done when the destroyed event named the piece (the engine deletes a created piece
		// deferred, so disabled or deleted alone would miss it); the stored list's count of its base is logged before and after.
		void ServeStore(const Protocol::WorkshopRequest& a_request)
		{
			const ServingScope serving;
			const auto facts = FactsOf(a_request);
			if (const auto why = SharedWorkshop::Refusal(a_request.op, facts)) {
				Answer(a_request, *why, 0);
				return;
			}
			const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			if (!target || !bench) {
				Answer(a_request, Protocol::WorkshopAnswer::Why::kNoSuchPiece, 0);
				return;
			}
			const auto base = target->GetObjectReference();
			const auto baseId = BaseIdOf(*target);  // (a templated turret: the turret workshop mode built)
			const auto before = StoredCount(*bench, baseId);
			destroyedHere = 0;
			// A wire has no stored entry to make (nothing makes it, and nothing is yielded): a store of one is the engine's scrap of it,
			// RemoveWire (its ends, the grids and the budget).
			Trace::Mark(Trace::MarkId::kWsServe, a_request.target, a_request.op);
			LinkLoose(*target, *bench);
			const auto steps = IsWire(base) ? RemoveWire(*target, *bench) : StorePiece(*target, *bench);
			const auto after = StoredCount(*bench, baseId);
			const bool gone = destroyedHere == a_request.target || target->IsDisabled() || target->IsDeleted();
			REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X} stored for player {}'s request {}: {} | stored {} -> {}{}", a_request.target, baseId, a_request.workshop,
				a_request.playerId, a_request.seq, steps, before, after, gone ? "" : " (the engine left it standing)");
			Answer(a_request, gone ? Protocol::WorkshopAnswer::Why::kApplied : Protocol::WorkshopAnswer::Why::kFailed, gone ? a_request.target : 0);
		}

		// Whether an actor uses the furniture or has it reserved: a settler asleep in the bed, someone on their way to the
		// chair, our own player sitting in it. The engine's own reads of the reference's furniture markers
		// (Equipment::FrameUseOf: TESObjectREFR::GetMarkerUser for every enabled marker, HasUsersOtherThan), and what our
		// player's process says it sits in. False for anything that is no furniture. The main thread.
		bool FurnitureInUse(RE::TESObjectREFR& a_ref)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto middle = player && player->currentProcess ? player->currentProcess->middleHigh : nullptr;
			if (const auto occupied = middle ? middle->occupiedFurniture.get() : nullptr; occupied && occupied.get() == &a_ref) {
				return true;
			}
			const auto use = Equipment::FrameUseOf(&a_ref);
			return use.used > 0 || use.othersThanPlayer;
		}

		// What the host's game asks of its own reference before a move (SharedMove::Target): only of one of the workbench's own
		// pieces that is no actor, as the scrap's and the store's tests are (a settler is linked to the bench like a piece).
		// Each is a read: the form id; the engine's Accept test; TESObjectREFR::CanBeMoved (true for any reference made in
		// the game, and for a pre-placed one by its base's kind: the engine's grab marks one that fails it before it moves
		// it, which a move for a friend never does); the scrap's and the store's own tests; the furniture markers.
		SharedMove::Target TargetOf(RE::TESObjectREFR& a_target)
		{
			SharedMove::Target target;
			target.builtHere = Protocol::IsRuntimeRef(a_target.GetFormID());
			target.canSelect = EngineCanSelect(a_target);
			target.canBeMoved = a_target.CanBeMoved();
			target.canScrap = CanScrap(a_target);
			target.canStore = EngineCanStore(a_target);
			target.inUse = FurnitureInUse(a_target);
			return target;
		}

		std::string TargetText(const SharedMove::Target& a_target)
		{
			return std::format("target={} builtHere={} canSelect={} canBeMoved={} canScrap={} canStore={} inUse={}", SharedMove::Name(SharedMove::JudgeTarget(a_target)),
				a_target.builtHere, a_target.canSelect, a_target.canBeMoved, a_target.canScrap, a_target.canStore, a_target.inUse);
		}

		// Whether a piece standing on the one being moved can go along: it is one of the workbench's own pieces the host's
		// engine would itself let a player move (the target tests, no furniture in use), no copy, no wire, nothing snapped
		// to it for power, its 3D in, not held, and the cell it ends up in is loaded. a_from and a_to: where the moved piece stood and
		// is asked to stand.
		// Null: it can. Else why not, for the log.
		const char* WhyNotCarried(RE::TESObjectREFR& a_child, const RE::TESObjectREFR* a_bench, const SharedMove::Transform& a_from, const SharedMove::Transform& a_to)
		{
			if (!a_bench || a_child.IsDeleted() || a_child.IsDisabled()) {
				return "deleted or disabled";
			}
			if (!a_child.Get3D()) {
				return "no 3D";
			}
			if (InHostsHands(a_child)) {
				return "in the host's hands";
			}
			if (IsCopy(&a_child)) {
				return "a friend's piece";
			}
			if (IsWire(a_child.GetObjectReference())) {
				return "a wire";
			}
			if (BenchOf(a_child) != a_bench) {
				return "not linked to the workbench";
			}
			if (HasSnappedPower(a_child)) {
				return "snapped for power";
			}
			if (SharedMove::JudgeTarget(TargetOf(a_child)) != SharedMove::TargetRule::kMovable) {
				return "not movable";
			}
			return CellReadyFor(a_child, SharedMove::Carried(TransformOf(a_child), a_from, a_to)) ? nullptr : "its new cell isn't ready";
		}

		// Whether what our player holds in workshop mode hangs on this piece: a held piece one wire away, or a wire being strung to
		// it. The move takes the piece's wires off and strings them again to where their other ends stand, and the engine's own
		// put-down strings the held piece's again too: never both at once.
		bool TiedToHeld(RE::TESObjectREFR& a_piece)
		{
			const auto held = PlacementNow().Holds() ? PlacementRef() : nullptr;
			if (!held || held.get() == &a_piece) {
				return false;
			}
			const auto endsAt = [](const RE::TESObjectREFR& a_wire, const RE::TESObjectREFR* a_end) {
				return std::ranges::any_of(EndsOf(a_wire), [&](const auto& a_one) { return a_one.get() == a_end; });
			};
			if (IsWire(held->GetObjectReference())) {
				static REL::Relocation<RE::ObjectRefHandle*> firstEnd{ WIRE_FIRST_END };
				static REL::Relocation<RE::ObjectRefHandle*> secondEnd{ WIRE_TARGET };
				return firstEnd->get().get() == &a_piece || secondEnd->get().get() == &a_piece || endsAt(*held, &a_piece);
			}
			return std::ranges::any_of(WiresOf(a_piece), [&](const auto& a_wire) { return endsAt(*a_wire, held.get()); }) ||
			       std::ranges::any_of(WiresOf(*held), [&](const auto& a_wire) { return endsAt(*a_wire, &a_piece); });
		}

		// What a move asks of our piece and of where it is to go, besides SharedWorkshop::Facts (SharedMove::Refusal). a_atBench:
		// the target is one of the workbench's own pieces (SharedWorkshop::Facts::targetAtBench).
		SharedMove::MoveFacts MoveFactsOf(const Protocol::WorkshopRequest& a_request, bool a_atBench)
		{
			SharedMove::MoveFacts facts;
			const auto            bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			const auto            target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
			const auto            placement = PlacementNow();
			facts.hostHolds = placement.Holds();
			const RE::NiPoint3 at{ a_request.position[0], a_request.position[1], a_request.position[2] };
			if (target && !target->IsDeleted()) {
				const auto base = target->GetObjectReference();
				facts.targetPicked = placement.handle != 0 && placement.handle == target->GetHandle().get_handle();
				facts.actor = target->As<RE::Actor>() != nullptr || (base && base->As<RE::TESNPC>() != nullptr);
				if (a_atBench && !NoTurretActor(*target)) {
					// A turret passes the tests. The engine's would let an armor rack pass too: it stays where its builder put it,
					// like any actor but a turret (no target: refused as no workshop item).
					facts.target = TargetOf(*target);
				}
				facts.power = IsPowerPieceRef(*target) || TiedToPower(*target);
				facts.snappedPower = HasSnappedPower(*target);
				facts.tiedToHeld = TiedToHeld(*target);
				facts.stacked = HasStackChildren(*target);
				if (facts.stacked && a_atBench) {
					const auto here = TransformOf(*target);
					const auto there = SharedMove::Asked(a_request, here.scale);
					// A move that tilts the piece cannot carry what stands on it (Carried turns the heading only).
					facts.childrenRefused = std::fabs(there.rotation[0] - here.rotation[0]) > 0.01f || std::fabs(there.rotation[1] - here.rotation[1]) > 0.01f;
					const auto below = StackDescendants(*target);
					facts.stackChildren = below.size();
					for (const auto& child : below) {
						facts.childHeld = facts.childHeld || InHostsHands(*child);
						facts.tiedToHeld = facts.tiedToHeld || TiedToHeld(*child);
						if (facts.childrenRefused) {
							continue;
						}
						if (const auto why = WhyNotCarried(*child, bench, here, there)) {
							facts.childrenRefused = true;
							facts.refusedChild = child->GetFormID();
							facts.refusedWhy = why;
						}
					}
				}
				facts.cellReady = CellReadyFor(*target, SharedMove::Asked(a_request, 1.0f));
			}
			facts.inReach = bench && bench->data.location.GetDistance(at) <= BUILD_REACH;
			facts.inArea = facts.inReach && InBuildArea(*bench, at);
			return facts;
		}

		// Workshop mode's "new item mode" byte set to 1 (a piece moved, not a new one) for the move of a piece of ours, and put
		// back after: MakeReferenceStatic then takes its moved branch (no scripts started again, no loaded event, no initial
		// power state). It is 1 already unless the host has a new piece's ghost in hand (0), which must find it 0 again: the general
		// pick would take the ghost's place with the piece under the crosshair (+3820F0, 2194909). Nothing reads it in between. The
		// pick, the placement update (+37E6A0, from the job +BD5660, 2227555) and the menu's keys (the input poll +C34EB0,
		// 2228927, from the jobs +BD65A0, 2227608, and +BD6850, 2227611) all run inside Main::Update, which waits for its jobs
		// (+BD51C0, 2227538), and our frame runs outside it.
		struct MovedItemScope
		{
			std::uint8_t* byte;
			std::uint8_t  before;

			MovedItemScope()
			{
				static REL::Relocation<std::uint8_t*> moving{ MOVING_ITEM };
				byte = moving.get();
				before = *byte;
				*byte = 1;
			}

			~MovedItemScope() { *byte = before; }

			MovedItemScope(const MovedItemScope&) = delete;
			MovedItemScope& operator=(const MovedItemScope&) = delete;
		};

		// The engine's drop of a moved piece on a piece of ours, as SharedMove::Move drives it.
		struct MoveEngine
		{
			RE::TESObjectREFR&    ref;
			RE::TESObjectREFR&    bench;
			SharedMove::Transform to;
			std::string           log;
			std::vector<StrungWire> strung;  // the wires taken off for the move (kPowerOut), strung again after it (kPowerIn)

			BenchScope     Bench() { return BenchScope{ bench }; }
			MovedItemScope Moving() { return MovedItemScope{}; }

			void Do(SharedMove::MoveStep a_step)
			{
				using ref_t = void (*)(RE::TESObjectREFR&);
				using furniture_t = void (*)(RE::TESObjectREFR&, bool);
				using navmesh_t = void (*)(RE::TESObjectREFR*, bool);
				using source_t = RE::BSTEventSource<RE::Workshop::ItemMovedEvent>* (*)();
				static REL::Relocation<ref_t>            makeStatic{ MAKE_REFERENCE_STATIC };
				static REL::Relocation<furniture_t>      furniture{ SET_FURNITURE_USED };
				static REL::Relocation<navmesh_t>        navmesh{ UPDATE_DYNAMIC_NAVMESH };
				static REL::Relocation<ref_t>            recount{ RECALCULATE_RESOURCES };
				static REL::Relocation<source_t>         source{ MOVED_EVENT_SOURCE };
				const auto                                 actor = ref.As<RE::Actor>();
				static REL::Relocation<RE::BGSKeyword**> stack{ STACK_KEYWORD };
				log += std::format("{}{}", log.empty() ? "" : " ", SharedMove::Name(a_step));
				switch (a_step) {
				case SharedMove::MoveStep::kPowerOut: {
					strung = PowerOff(ref, bench);
					log += std::format("({} wires)", strung.size());
					break;
				}
				case SharedMove::MoveStep::kPowerIn:
					if (!PowerOn(ref, bench, strung)) {
						log += "(no workshop data)";
					}
					strung.clear();
					break;
				case SharedMove::MoveStep::kFurnitureTaken:
					furniture(ref, true);
					break;
				case SharedMove::MoveStep::kStackLink:
					if (*stack && ref.GetLinkedRef(*stack)) {
						ref.SetLinkedRef(nullptr, *stack);
						log += "(unlinked)";
					}
					break;
				case SharedMove::MoveStep::kTransform:
					ref.SetLocationOnReference({ to.position[0], to.position[1], to.position[2] });
					ref.SetAngleOnReference({ to.rotation[0], to.rotation[1], to.rotation[2] });
					if (actor) {
						actor->SetPosition({ to.position[0], to.position[1], to.position[2] }, true);  // a turret: its character controller too
					}
					ref.Update3DPosition(true);
					break;
				case SharedMove::MoveStep::kStatic:
					if (actor) {
						log += "(actor: no havok body to make static)";
						IntoItsCell(ref);  // the hand-over MakeReferenceStatic makes for every other piece
						break;
					}
					makeStatic(ref);
					break;
				case SharedMove::MoveStep::kFurnitureFree:
					furniture(ref, false);
					break;
				case SharedMove::MoveStep::kMovedEvent:
					if (const auto events = source()) {
						RE::Workshop::ItemMovedEvent event{ RE::NiPointer<RE::TESObjectREFR>{ &bench }, RE::NiPointer<RE::TESObjectREFR>{ &ref } };
						events->Notify(event);
					} else {
						log += "(no event source)";
					}
					break;
				case SharedMove::MoveStep::kNavmesh:
					navmesh(&ref, true);
					break;
				case SharedMove::MoveStep::kResources:
					recount(bench);
					break;
				}
			}
		};

		// Moves a piece of ours there with the engine's steps (SharedMove::MOVE_STEPS); what ran. The moved event among them
		// runs our own MovedSink, which reports the piece to every game as it does a move of the host's own.
		// The steps for one piece: the power steps only for one on a grid or with power links, no stack link cleared for one that is
		// carried with the piece it stands on.
		std::string MoveOne(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, const SharedMove::Transform& a_to, bool a_carried)
		{
			const RE::NiPointer<RE::TESObjectREFR> held{ &a_ref };  // across every step
			const bool                             power = TiedToPower(a_ref);
			MoveEngine                             engine{ a_ref, a_bench, a_to, {}, {} };
			SharedMove::Move(engine, a_carried ? (power ? std::span<const SharedMove::MoveStep>{ SharedMove::CARRIED_POWER_STEPS } : std::span<const SharedMove::MoveStep>{ SharedMove::CARRIED_STEPS }) :
			                                     (power ? std::span<const SharedMove::MoveStep>{ SharedMove::POWER_MOVE_STEPS } : std::span<const SharedMove::MoveStep>{ SharedMove::MOVE_STEPS }));
			return engine.log;
		}

		// Moves a piece of ours there with the engine's steps (SharedMove::MOVE_STEPS and its power variants); what ran. The moved
		// event among them runs our own MovedSink, which reports the piece to every game as it does a move of the host's own. Every
		// piece standing on it goes with it and stays standing on it (SharedMove::Carried), each with the same steps: the engine's
		// own grab carries a stack along, which the refusal checked could be done for all (WhyNotCarried).
		std::string MovePiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, const SharedMove::Transform& a_to)
		{
			const auto from = TransformOf(a_ref);
			const auto below = StackDescendants(a_ref);
			std::vector<SharedMove::Transform> before;
			for (const auto& child : below) {
				before.push_back(TransformOf(*child));
			}
			const HighlightOff highlightOff{ a_ref, below };
			auto log = MoveOne(a_ref, a_bench, a_to, false);
			for (std::size_t i = 0; i < below.size(); ++i) {
				log += std::format(" | carried {:08X}: {}", below[i]->GetFormID(), MoveOne(*below[i], a_bench, SharedMove::Carried(before[i], from, a_to), true));
			}
			++movesServed;
			return log;
		}

		// A friend's move refused: the facts it was refused on, said (as the request comes, OnRequest, or as it is served).
		void LogMoveRefused(const Protocol::WorkshopRequest& a_request, const SharedMove::MoveFacts& a_move)
		{
			REX::INFO("WorkshopSync: the move of our {:08X} for player {}'s request {} refused (hostHolds={} tied={} picked={} actor={} power={} stacked={} inArea={} inReach={} cellReady={} {})",
				a_request.target, a_request.playerId, a_request.seq, a_move.hostHolds, a_move.tiedToHeld, a_move.targetPicked, a_move.actor, a_move.power, a_move.stacked, a_move.inArea, a_move.inReach,
				a_move.cellReady, TargetText(a_move.target));
			if (a_move.childrenRefused || a_move.stackChildren > SharedMove::MAX_CARRIED) {
				const auto child = a_move.refusedChild != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(a_move.refusedChild) : nullptr;
				const auto base = child ? child->GetObjectReference() : nullptr;
				REX::INFO("WorkshopSync: ...{} piece(s) stand on {:08X}; the first that can't go along: {:08X} (base {:08X}): {}; {}", a_move.stackChildren, a_request.target,
					a_move.refusedChild, base ? base->GetFormID() : 0, child ? a_move.refusedWhy : a_move.childrenRefused ? "the move tilts the piece" : "too many", child ? TargetText(TargetOf(*child)) : std::string{});
			}
		}

		// A friend's move of one of our pieces: checked again now (the piece may have gone, or be in the host's hands, or wired
		// since the request came), then moved, and answered with the piece's id once it stands where the request put it. False:
		// not yet, what the host holds hangs on the piece (SharedMove::Waits), asked again the next frame. a_waited: since it came.
		bool ServeMove(const Protocol::WorkshopRequest& a_request, Clock::duration a_waited)
		{
			const ServingScope serving;
			const auto facts = FactsOf(a_request);
			const auto move = MoveFactsOf(a_request, facts.targetAtBench);
			if (SharedMove::Waits(facts, move, a_waited)) {
				return false;
			}
			if (const auto why = SharedMove::Refusal(facts, move)) {
				LogMoveRefused(a_request, move);
				Answer(a_request, *why, 0);
				return true;
			}
			const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			if (!target || !bench) {
				Answer(a_request, Protocol::WorkshopAnswer::Why::kNoSuchPiece, 0);
				return true;
			}
			const auto from = TransformOf(*target);
			const auto fromCell = CellIdOf(*target);
			const auto asked = SharedMove::Asked(a_request, from.scale);
			LinkLoose(*target, *bench);
			const auto steps = MovePiece(*target, *bench, asked);
			const auto now = TransformOf(*target);
			const bool arrived = SharedMove::Arrived(now, asked);
			REX::INFO("WorkshopSync: our {:08X} at workbench {:08X} moved for player {}'s request {} from {} to {}: {} | cell {:08X} -> {:08X}{}", a_request.target, a_request.workshop,
				a_request.playerId, a_request.seq, PlaceText(from), PlaceText(asked), steps, fromCell, CellIdOf(*target), arrived ? std::string{} : std::format(" (it stands at {})", PlaceText(now)));
			Answer(a_request, arrived ? Protocol::WorkshopAnswer::Why::kApplied : Protocol::WorkshopAnswer::Why::kFailed, arrived ? a_request.target : 0);
			return true;
		}

		// A build or a wire waiting to be made (workshop mode open here, or the piece's 3D not there yet), or a scrap, a store
		// or a repair waiting to be done: made and answered when it may be, refused when it waited too long.
		void MakeRequests(Clock::time_point a_now)
		{
			if (making.empty() || answersHeld) {  // wsmode hold: taken, not made or answered yet
				return;
			}
			// The host building in workshop mode is the point: nothing of its workshop mode holds a finish off (the finish sets
			// the engine's new-item byte itself: NewItemScope).
			std::erase_if(making, [&](Making& a_making) {
				const auto& request = a_making.request;
				if (request.op == Protocol::WorkshopRequestOp::kScrap) {
					ServeScrap(request);  // one engine call, now (out of the request's handler)
					return true;
				}
				if (request.op == Protocol::WorkshopRequestOp::kStore) {
					ServeStore(request);
					return true;
				}
				if (request.op == Protocol::WorkshopRequestOp::kRepair) {
					ServeRepair(request);
					return true;
				}
				if (request.op == Protocol::WorkshopRequestOp::kMove) {
					return ServeMove(request, a_now - a_making.since);
				}
				const bool  wire = request.op == Protocol::WorkshopRequestOp::kWire;
				const auto  ref = wire ? RE::NiPointer<RE::TESObjectREFR>{} : a_making.ref.get();
				if (!wire && !ref) {
					Answer(request, Protocol::WorkshopAnswer::Why::kFailed, 0);
					return true;
				}
				switch (SharedWorkshop::Ready(wire || ref->Get3D() != nullptr, a_now - a_making.since)) {
				case SharedWorkshop::Readiness::kWait:
					return false;
				case SharedWorkshop::Readiness::kNoModel:
					if (ref) {
						Bury(*ref);
					}
					Answer(request, Protocol::WorkshopAnswer::Why::kFailed, 0);
					return true;
				case SharedWorkshop::Readiness::kReady:
					break;
				}
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(request.workshop);
				if (!bench) {
					if (ref) {
						Bury(*ref);
					}
					Answer(request, Protocol::WorkshopAnswer::Why::kBenchNotLoaded, 0);
					return true;
				}
				if (wire) {
					const ServingScope serving;
					const auto         facts = FactsOf(request);
					if (const auto why = SharedWorkshop::Refusal(request.op, facts)) {
						Answer(request, *why, 0);
						SayWireRefused(request, *why);
						return true;
					}
					Trace::Mark(Trace::MarkId::kWsServe, request.wireFrom, request.op);
					auto& from = *SaveGuard::LookUp<RE::TESObjectREFR>(request.wireFrom);
					auto& to = *SaveGuard::LookUp<RE::TESObjectREFR>(request.wireTo);
					LinkLoose(from, *bench);
					LinkLoose(to, *bench);
					const auto made = MakeWire(from, to, *bench);
					Answer(request, made ? Protocol::WorkshopAnswer::Why::kApplied : Protocol::WorkshopAnswer::Why::kFailed, made ? made->GetFormID() : 0);
					if (!made) {
						SayWireRefused(request, Protocol::WorkshopAnswer::Why::kFailed);
					}
					return true;
				}
				Trace::Mark(Trace::MarkId::kWsServe, ref->GetFormID(), request.op);
				const auto steps = FinishPiece(*ref, *bench, true);
				REX::INFO("WorkshopSync: {:08X} (base {:08X}) built for player {} at workbench {:08X}: {}", ref->GetFormID(), request.base, request.playerId, request.workshop, steps);
				Answer(request, Protocol::WorkshopAnswer::Why::kApplied, ref->GetFormID());
				return true;
			});
		}

		// What a 3D holds, for the wire count's log: its root's name and type, its geometries, and how many of those (and of the
		// nodes) are culled (NiAVObject's app-culled flag, which Budget::AddObject's walk skips).
		std::string Describe3D(RE::NiAVObject* a_root)
		{
			if (!a_root) {
				return "no 3D";
			}
			std::size_t nodes = 0, geometries = 0, culledNodes = 0, culledGeometries = 0;
			std::vector<RE::NiAVObject*> todo{ a_root };
			while (!todo.empty() && nodes + geometries < 4096) {
				const auto object = todo.back();
				todo.pop_back();
				if (object->IsGeometry()) {
					++geometries;
					culledGeometries += object->GetAppCulled();
				} else {
					++nodes;
					culledNodes += object->GetAppCulled();
				}
				if (const auto node = object->IsNode()) {
					for (const auto& child : node->children) {  // the array runs to its capacity: empty slots are null
						if (child) {
							todo.push_back(child.get());
						}
					}
				}
			}
			return std::format("root '{}' ({}) culled={}: {} nodes ({} culled), {} geometries ({} culled), bound radius {:.0f}", a_root->name.c_str() ? a_root->name.c_str() : "",
				a_root->GetRTTI() && a_root->GetRTTI()->GetName() ? a_root->GetRTTI()->GetName() : "?", a_root->GetAppCulled(), nodes, culledNodes, geometries, culledGeometries,
				a_root->worldBound.fRadius);
		}

		// The host's wires made for friends, counted in the budget once their spline is drawn (WIRE_SETTLE after they were
		// made, as the moved-wire check waits). Counted only when the budget's AddObject added something (its walk counts the
		// 3D's drawn geometry: a spline not built yet adds 0), else tried again each frame until WIRE_COUNT_GIVE_UP, then let
		// be with a warning that says what the 3D held (wiresUncounted). One that shows nothing meanwhile is asked to be drawn
		// again, a few times (WireAgain::Redraws).
		void CountWiresLater(Clock::time_point a_now)
		{
			if (wiresToCount.empty()) {
				return;
			}
			using ref_t = void (*)(RE::TESObjectREFR&);
			static REL::Relocation<ref_t>          budget{ BUDGET_ADD_OBJECT };
			static REL::Relocation<std::uint32_t*> triangles{ BUDGET_TRIANGLES };
			static REL::Relocation<std::uint32_t*> draws{ BUDGET_DRAWS };
			std::erase_if(wiresToCount, [&](WireToCount& a_wire) {
				if (a_now - a_wire.since < WIRE_SETTLE) {
					return false;
				}
				const auto wire = a_wire.wire.get();
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_wire.bench);
				if (!wire || wire->IsDeleted() || !bench) {
					return true;
				}
				const bool giveUp = a_now - a_wire.since >= WIRE_COUNT_GIVE_UP;
				const auto root = wire->Get3D();
				if (!root) {
					if (giveUp) {
						++wiresUncounted;
						REX::WARN("WorkshopSync: our wire {:08X} for a friend has no 3D after {} s: not counted in workbench {:08X}'s budget", wire->GetFormID(),
							std::chrono::duration_cast<std::chrono::seconds>(WIRE_COUNT_GIVE_UP).count(), a_wire.bench);
					}
					return giveUp;
				}
				std::int64_t addedTriangles = 0, addedDraws = 0;
				{
					BudgetScope totals{ *bench };
					const auto  t0 = *triangles;
					const auto  d0 = *draws;
					budget(*wire);
					addedTriangles = static_cast<std::int64_t>(*triangles) - t0;
					addedDraws = static_cast<std::int64_t>(*draws) - d0;
				}
				if (addedTriangles == 0 && addedDraws == 0) {
					if (giveUp) {
						++wiresUncounted;
						REX::WARN("WorkshopSync: our wire {:08X} for a friend added nothing to workbench {:08X}'s budget in {} s, drawn again {} times (the budget's walk found no drawn geometry): {}",
							wire->GetFormID(), a_wire.bench, std::chrono::duration_cast<std::chrono::seconds>(WIRE_COUNT_GIVE_UP).count(), a_wire.redraws.Asked(), Describe3D(root));
					} else if (const auto tasks = RE::TaskQueueInterface::GetSingleton(); tasks && a_wire.redraws.Due(a_wire.since, a_now)) {
						tasks->QueueRebuildBendableSpline(*wire, false, nullptr);
						REX::INFO("WorkshopSync: our wire {:08X} for a friend has its 3D and shows nothing: asked to be drawn again ({} of {})", wire->GetFormID(), a_wire.redraws.Asked(),
							WireAgain::MAX_REDRAWS);
					}
					return giveUp;
				}
				RecountBench(*bench);  // the power rating once more with the wire drawn (the rig saw the light powered late)
				++wiresCounted;
				REX::INFO("WorkshopSync: our wire {:08X} for a friend counted in workbench {:08X}'s budget after {} ms, drawn again {} times: triangles {:+}, draws {:+} ({})", wire->GetFormID(), a_wire.bench,
					std::chrono::duration_cast<std::chrono::milliseconds>(a_now - a_wire.since).count(), a_wire.redraws.Asked(), addedTriangles, addedDraws, Describe3D(root));
				return true;
			});
		}
	}
}
