#include "game/VehicleModels.h"

#include "MainThread.h"
#include "game/Collisions.h"
#include "game/Equipment.h"
#include "game/Hud.h"
#include "game/ModelCopy.h"
#include "game/OpenMenus.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/Seats.h"
#include "game/StandInSeat.h"
#include "game/UiMainMenuEntry.h"
#include "game/WorkshopCells.h"

#include <set>

namespace VehicleModels
{
	namespace
	{
		using VehicleRules::Clock;

		// PlacingPreview's, which has what is known of them.
		constexpr REL::ID CELL_DYNAMIC_NODE{ 2200580 };
		constexpr REL::ID KEEP_VISIBLE{ 2317373 };
		constexpr REL::ID KEEP_VISIBLE_END{ 2317374 };
		constexpr REL::ID VISIBILITY_DATA{ 4796381 };

		// The physics, 1.11.240, read statically and then run once in a game (one model on a path, stood on, walked into, shot):
		// - bhkWorld::AddObjects (ID 2277719) is called as the engine's own "all children, forced" helper calls it
		//   (+776590, ID 2212200): recurse, notify, a group of 0 (then each body keeps its own, or its layer's), force.
		// - bhkWorld::RemoveObjects (+18768A0, ID 2277721) takes the world's write lock itself. Forced, as without it a model whose
		//   root lacks the engine's havok flag is left in.
		// - A keyframed body with kSyncOnUpdate is moved by the engine as its node moves (+1881DD0, ID 2277967).
		constexpr std::size_t MAX_NODES = 512;  // the largest known has 464
		constexpr std::size_t MAX_KINDS = 32;   // models held at a time: the numbers come from other players' games
		constexpr std::uint32_t MOST_ADDS = 20;  // times one copy's bodies are put in again after something else took them out

		// One player's vehicle here.
		struct Vehicle
		{
			std::uint32_t               base = 0;
			RE::NiPointer<RE::NiNode>   copy;
			RE::NiPointer<RE::NiNode>   under;  // the node it hangs from, kept alive by us while it does; null: hung nowhere
			RE::NiPointer<RE::bhkWorld> world;  // the one its bodies are in, kept alive while they are; null: in none
			VehicleRules::Solid         solid;
			std::uint32_t               lost = 0;  // times its bodies were found out of the world
			bool                        hollow = false;  // a body of it is a mesh one walks about in (GoSolid)
		};

		// A kind of vehicle's model, the database's, held so a second copy costs no load. None: it can't be shown.
		struct Kind
		{
			RE::NiPointer<RE::NiNode> model;
			VehicleRules::Box         box;
		};

		VehicleRules::Sender             sender;
		VehicleRules::Shown              shown;
		std::map<std::uint32_t, Vehicle> vehicles;  // by player
		std::map<std::uint32_t, Kind>    kinds;     // by base
		// Let go of by DropAll, which may run off the main thread, where nothing of the engine's is freed: the next Frame or
		// Release does it.
		std::vector<RE::NiPointer<RE::NiNode>>   parkedNodes;
		std::vector<RE::NiPointer<RE::bhkWorld>> parkedWorlds;
		bool                             exiting = false;
		std::uint32_t                    copies = 0;
		std::uint32_t                    adds = 0;
		std::uint32_t                    lost = 0;
		std::uint32_t                    logged = 0;
		constexpr std::uint32_t          MAX_LOGS = 200;

		void Log(std::string_view a_line)
		{
			if (logged < MAX_LOGS) {
				++logged;
				REX::INFO("VehicleModels: {}", a_line);
			}
		}

		// As PlacingPreview's CellNode.
		RE::NiNode* CellNode(RE::TESObjectCELL& a_here, const std::array<float, 3>& a_at)
		{
			const auto node = [](RE::TESObjectCELL* a_cell) {
				using func_t = RE::NiNode* (*)(RE::TESObjectCELL*);
				static REL::Relocation<func_t> dynamicNode{ CELL_DYNAMIC_NODE };
				return a_cell && a_cell->IsAttached() && a_cell->loadedData && a_cell->loadedData->cell3D ? dynamicNode(a_cell) : nullptr;
			};
			if (a_here.IsInterior()) {
				return node(&a_here);
			}
			const auto tes = RE::TES::GetSingleton();
			const auto grid = tes ? tes->gridCells : nullptr;
			if (!grid) {
				return nullptr;
			}
			const auto x = WorkshopCells::Grid(a_at[0]);
			const auto y = WorkshopCells::Grid(a_at[1]);
			for (std::uint32_t i = 0; i < grid->dimension; ++i) {
				for (std::uint32_t j = 0; j < grid->dimension; ++j) {
					const auto gridCell = grid->Get(i, j);
					const auto cell = gridCell ? gridCell->cell : nullptr;
					const auto exterior = cell ? cell->cellData.exterior : nullptr;
					if (exterior && exterior->cellX == x && exterior->cellY == y) {
						return node(cell);
					}
				}
			}
			return nullptr;
		}

		void KeepVisible(REL::ID a_call, RE::NiNode* a_copy)
		{
			using func_t = void (*)(void*, RE::NiAVObject*);
			static REL::Relocation<void**> data{ VISIBILITY_DATA };
			if (*data) {
				REL::Relocation<func_t>{ a_call }(*data, a_copy);
			}
		}

		// A reference's place: where its 3D is drawn (a mod may move that first), else its own. The engine's matrix has a node's
		// own axes one after the other (entry[1] is where its front points), as ObjectShare's has its rows.
		std::optional<VehicleRules::Place> PlaceOf(RE::TESObjectREFR& a_ref)
		{
			const auto cell = a_ref.GetParentCell();
			if (!cell) {
				return std::nullopt;
			}
			VehicleRules::Place place;
			if (cell->IsInterior()) {
				place.cell = cell->GetFormID();
			} else {
				place.worldspace = cell->worldSpace ? cell->worldSpace->GetFormID() : 0;
			}
			if (const auto root = a_ref.Get3D()) {
				const auto& at = root->world.translate;
				const auto& r = root->world.rotate.entry;
				place.pose = { { at.x, at.y, at.z }, ObjectShare::ToAngles({ ObjectShare::Vec3{ r[0].x, r[0].y, r[0].z }, ObjectShare::Vec3{ r[1].x, r[1].y, r[1].z }, ObjectShare::Vec3{ r[2].x, r[2].y, r[2].z } }) };
			} else {
				const auto& at = a_ref.data.location;
				const auto& turn = a_ref.data.angle;
				place.pose = { { at.x, at.y, at.z }, { turn.x, turn.y, turn.z } };
			}
			return place;
		}

		// The model of a base a friend's game named: only of furniture one sits in (Seats::IsSeatBase), as the number came from
		// another player's game. Loaded on this thread the first time, as soon as it is told.
		const Kind* KindOf(std::uint32_t a_base)
		{
			if (const auto it = kinds.find(a_base); it != kinds.end()) {
				return it->second.model ? &it->second : nullptr;
			}
			if (kinds.size() >= MAX_KINDS) {
				return nullptr;
			}
			auto&      kind = kinds[a_base];
			const auto refuse = [&](std::string_view a_why) -> const Kind* {
				Log(std::format("{:08X} is not shown: {}", a_base, a_why));
				return nullptr;
			};
			const auto base = RE::TESForm::GetFormByID<RE::TESBoundObject>(a_base);
			const auto shape = base && Seats::IsSeatBase(base) ? RE::fallout_cast<RE::TESModel*>(static_cast<RE::TESForm*>(base)) : nullptr;
			const auto path = shape ? shape->GetModel() : nullptr;
			if (!path || !*path) {
				return refuse("no furniture one sits in, or no model");
			}
			const auto began = Clock::now();
			int        error = 0;
			const auto model = ModelCopy::Load(path, error);
			if (!model) {
				return refuse(std::format("its model '{}' did not load (error {})", path, error));
			}
			const auto took = std::chrono::duration<float, std::milli>(Clock::now() - began).count();
			const auto scan = ModelCopy::Walk(model.get(), [](RE::NiAVObject*) {}, MAX_NODES);
			if (scan.capped) {
				return refuse("too many nodes");
			}
			const auto& low = base->boundData.boundMin;
			const auto& high = base->boundData.boundMax;
			kind.box = { { static_cast<float>(low.x), static_cast<float>(low.y), static_cast<float>(low.z) }, { static_cast<float>(high.x), static_cast<float>(high.y), static_cast<float>(high.z) } };
			kind.model = model;
			Log(std::format("'{}' of {:08X} loaded in {:.1f} ms: {} nodes, {} with collision", path, a_base, took, scan.nodes, scan.collisions));
			return &kind;
		}

		// How many bodies the copy has, and how many of them its world holds.
		std::pair<int, int> Bodies(const Vehicle& a_vehicle)
		{
			static std::vector<RE::NiAVObject*> stack;
			int all = 0;
			int added = 0;
			Collisions::ForEach(a_vehicle.copy.get(), [&](RE::bhkNPCollisionObject* a_collision) {
				++all;
				RE::hknpBodyId id{};
				a_collision->GetBodyId(id);
				std::uint32_t raw = 0;
				std::memcpy(&raw, &id, sizeof(raw));
				if (a_vehicle.world && raw != 0x7FFFFFFF && a_vehicle.world->IsBodyAdded(id)) {
					++added;
				}
			}, stack);
			return { all, added };
		}

		// Its bodies into the world the cell has: hung and updated first, so they go in where it stands. Then keyframed, and moved
		// by the engine as the node moves.
		void GoSolid(Vehicle& a_vehicle, RE::TESObjectCELL& a_here)
		{
			const auto world = a_here.GetbhkWorld();
			if (!world || a_vehicle.world || !a_vehicle.under) {
				return;
			}
			a_vehicle.world = RE::NiPointer<RE::bhkWorld>{ world };
			++adds;
			world->AddObjects(a_vehicle.copy.get(), true, true, 0, true, nullptr);
			a_vehicle.hollow = false;
			Collisions::ForEach(a_vehicle.copy.get(), [&](RE::bhkNPCollisionObject* a_collision) {
				a_collision->SetMotionType(RE::hknpMotionPropertiesId::Preset::kKeyframed);
				a_collision->flags.flags |= static_cast<std::uint16_t>(RE::bhkNPCollisionObjectBase::Flag::kSyncOnUpdate);
				// A shape that isn't convex: a ferry's, a carrier's. Within its box is no more than aboard. (Its first field after the
				// engine's reference count, by CommonLibF4's layout; not yet seen in a game, so it is logged.)
				const auto body = a_collision->GetBody();
				if (body && body->m_shape) {
					std::uint16_t flags = 0;
					std::memcpy(&flags, &body->m_shape->m_flags, sizeof(flags));
					if ((flags & static_cast<std::uint16_t>(RE::hknpShape::FlagsEnum::kIsConvexShape)) == 0) {
						a_vehicle.hollow = true;
					}
				}
			});
			Log(std::format("vehicle {:08X} is solid{}", a_vehicle.base, a_vehicle.hollow ? ", hollow" : ""));
		}

		// Its bodies out of the world, before anything is let go. Frees nothing: the world is still held.
		void GoSoft(Vehicle& a_vehicle)
		{
			if (a_vehicle.world) {
				RE::bhkWorld::RemoveObjects(a_vehicle.copy.get(), true, true);
			}
		}

		// Off the cell's 3D. Frees nothing: the copy is still held, and the node it hung from.
		void Unhang(Vehicle& a_vehicle)
		{
			if (!a_vehicle.under) {
				return;
			}
			KeepVisible(KEEP_VISIBLE_END, a_vehicle.copy.get());
			if (a_vehicle.copy->parent == a_vehicle.under.get()) {
				a_vehicle.under->DetachChild(a_vehicle.copy.get());
			}
		}

		void TakeOff(Vehicle& a_vehicle)
		{
			GoSoft(a_vehicle);
			Unhang(a_vehicle);
		}

		bool Hang(Vehicle& a_vehicle, RE::NiNode* a_under)
		{
			a_under->AttachChild(a_vehicle.copy.get(), true);
			if (a_vehicle.copy->parent != a_under) {
				return false;
			}
			KeepVisible(KEEP_VISIBLE, a_vehicle.copy.get());
			a_vehicle.under = RE::NiPointer<RE::NiNode>{ a_under };
			return true;
		}

		void Place(Vehicle& a_vehicle, const VehicleRules::Pose& a_pose)
		{
			const auto turn = ObjectShare::FromAngles(a_pose.rotation);
			auto&      local = a_vehicle.copy->local;
			for (std::size_t axis = 0; axis < 3; ++axis) {
				for (std::size_t i = 0; i < 3; ++i) {
					local.rotate.entry[axis][i] = turn[axis][i];
				}
			}
			local.translate = { a_pose.position[0], a_pose.position[1], a_pose.position[2] };
			a_vehicle.copy->fadeAmount = 1.0f;
		}

		// The node our player stands on: the body under the character controller (Session's SupportOf).
		RE::NiAVObject* SupportOf(RE::PlayerCharacter& a_player)
		{
			const auto process = a_player.currentProcess;
			const auto controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
			const auto body = controller ? controller->supportBody : nullptr;
			return body ? body->GetSceneGraphObject() : nullptr;
		}

		bool Holds(const Vehicle& a_vehicle, const RE::NiAVObject* a_node)
		{
			for (auto node = a_node; node; node = node->parent) {
				if (node == a_vehicle.copy.get()) {
					return true;
				}
			}
			return false;
		}

		// One player's this frame. False: nothing of it is shown.
		bool Show(std::uint32_t a_player, const VehicleRules::View& a_view, RE::PlayerCharacter& a_us, RE::TESObjectCELL& a_here, Clock::time_point a_now)
		{
			const auto kind = KindOf(a_view.base);
			const bool sameSpace = a_here.IsInterior() ? a_view.place.cell == a_here.GetFormID() :
			                                             a_view.place.cell == 0 && a_here.worldSpace && a_view.place.worldspace == a_here.worldSpace->GetFormID();
			const auto under = kind && sameSpace ? CellNode(a_here, a_view.place.pose.position) : nullptr;
			if (!under) {
				return false;  // it goes with its cell, and is shown again once that is loaded
			}
			auto& vehicle = vehicles[a_player];
			if (vehicle.base != a_view.base) {
				TakeOff(vehicle);
				vehicle = Vehicle{ .base = a_view.base, .copy = ModelCopy::Duplicate(kind->model.get()) };
				if (vehicle.copy) {
					++copies;
					Log(std::format("player {}'s vehicle {:08X} is shown at {:.0f} {:.0f} {:.0f}", a_player, a_view.base, a_view.place.pose.position[0], a_view.place.pose.position[1], a_view.place.pose.position[2]));
				}
			}
			if (!vehicle.copy) {
				return true;  // (kept, so no copy is tried every frame)
			}
			// Over a border between two loaded cells it hangs from the other's node. Its bodies stay in the world, which both share,
			// so nobody who stands on it drops.
			if (vehicle.under && (vehicle.under.get() != under || vehicle.copy->parent != under)) {
				Unhang(vehicle);
				vehicle.under.reset();
			}
			const auto&  at = a_us.data.location;
			const std::array middle{ at.x, at.y, at.z + VehicleRules::MIDDLE };
			const auto   support = SupportOf(a_us);
			const bool   solid = vehicle.solid.Frame({ .place = a_view.place,
				  .driving = a_view.driving,
				  .inside = VehicleRules::Within(kind->box, a_view.place.pose, middle, vehicle.solid.IsSolid() ? VehicleRules::INSIDE_BY : VehicleRules::CLEAR_BY),
				  .hollow = vehicle.hollow,
				  .standing = support && Holds(vehicle, support) },
				a_now);
			if (vehicle.world && (!solid || vehicle.world.get() != a_here.GetbhkWorld())) {
				GoSoft(vehicle);  // before it is moved: a jump is made with its body off
				vehicle.world.reset();
			}
			Place(vehicle, a_view.place.pose);  // before it goes on, so the first frame does not draw it at the world's middle
			if (!vehicle.under && (vehicle.copy->parent || !Hang(vehicle, under))) {
				return true;
			}
			RE::NiUpdateData update{};
			vehicle.copy->Update(update);
			if (vehicle.world) {
				if (const auto [all, added] = Bodies(vehicle); added < all) {
					++vehicle.lost;
					++lost;
					Log(std::format("player {}'s vehicle: only {} of {} bodies are still in the world: put in anew", a_player, added, all));
					GoSoft(vehicle);
					vehicle.world.reset();
				}
			}
			if (solid && !vehicle.world && vehicle.lost < MOST_ADDS) {
				GoSolid(vehicle, a_here);
			}
			return true;
		}

		void TakeAllOff(std::string_view a_why)
		{
			if (vehicles.empty()) {
				return;
			}
			for (auto& [player, vehicle] : vehicles) {
				TakeOff(vehicle);
			}
			Log(std::format("{} vehicle(s) off: {}", vehicles.size(), a_why));
			vehicles.clear();
		}

		void FreeParked()
		{
			parkedNodes.clear();
			parkedWorlds.clear();
		}
	}

	VehicleRules::Sender::Said Say(RE::PlayerCharacter& a_player, const std::array<float, 3>& a_at)
	{
		std::optional<VehicleRules::Seated> seated;
		if (StandInSeat::InFurniture(static_cast<std::int32_t>(a_player.DoGetSitSleepState()))) {
			const auto middle = a_player.currentProcess ? a_player.currentProcess->middleHigh : nullptr;
			const auto seat = middle ? middle->occupiedFurniture.get() : nullptr;
			// Furniture one sits in alone: never a seat on an actor (a vertibird's), a workbench or a power armor frame.
			if (seat && !seat->IsDeleted() && Seats::IsSeatBase(seat->GetObjectReference())) {
				if (const auto place = PlaceOf(*seat)) {
					seated = VehicleRules::Seated{ .ref = seat->GetFormID(), .base = seat->GetObjectReference()->GetFormID(), .place = *place, .player = a_at };
				}
			}
		}
		const auto left = [](std::uint32_t a_ref) -> std::optional<VehicleRules::Place> {
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
			return ref && !ref->IsDeleted() && !ref->IsDisabled() ? PlaceOf(*ref) : std::nullopt;
		};
		return sender.Frame(seated, left, Clock::now());
	}

	void Hear(const Protocol::Vehicle& a_word)
	{
		shown.Hear(a_word, Clock::now());
	}

	void OnPlayerLeft(std::uint32_t a_playerId)
	{
		shown.Left(a_playerId);  // the next Frame takes it off
	}

	void Frame()
	{
		if (exiting) {
			return;
		}
		static std::vector<std::uint32_t> players;  // (kept, so a frame with no vehicle allocates nothing)
		players.clear();
		shown.Each([](std::uint32_t a_player, std::uint32_t) { players.push_back(a_player); });
		if (players.empty() && vehicles.empty() && parkedNodes.empty() && parkedWorlds.empty()) {
			return;
		}
		// Quitting to the main menu, or a death that ends there, is no load and no session's end.
		if (OpenMenus::MainMenuOpen() || UiMainMenuEntry::MainMenuThere()) {
			TakeAllOff("the main menu is open");
			return;
		}
		if (Hud::LoadingScreenUp()) {
			return;
		}
		FreeParked();
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto here = player ? player->GetParentCell() : nullptr;
		if (!here) {
			TakeAllOff("our player is in no cell");
			return;
		}
		const auto              now = Clock::now();
		std::set<std::uint32_t> seen;
		for (const auto id : players) {
			const auto driver = RemotePlayers::DriverOf(id);
			const auto view = shown.Now(id, driver.drawn, driver.loading, now);
			// Driven somewhere our game lacks it is not here; left standing where our game has it, it is, wherever they went.
			if (view && !(view->driving && driver.placeless) && Show(id, *view, *player, *here, now)) {
				seen.insert(id);
			}
		}
		std::erase_if(vehicles, [&](auto& a_entry) {
			if (seen.contains(a_entry.first)) {
				return false;
			}
			if (a_entry.second.under) {
				Log(std::format("player {}'s vehicle {:08X} is shown no more", a_entry.first, a_entry.second.base));
			}
			TakeOff(a_entry.second);
			return true;
		});
	}

	void DropAll()
	{
		if (exiting) {
			return;
		}
		for (auto& [player, vehicle] : vehicles) {
			TakeOff(vehicle);
			// The copy is kept for the next Frame, so a save costs no new one; the rest is not freed here: this may be the load's thread.
			parkedNodes.push_back(std::move(vehicle.under));
			parkedWorlds.push_back(std::move(vehicle.world));
			vehicle.under = nullptr;
			vehicle.world = nullptr;
			vehicle.solid.TakenOff();
		}
	}

	void OnGameLoaded()
	{
		if (exiting) {
			return;
		}
		DropAll();
		vehicles.clear();
		FreeParked();
		sender.Loaded();
	}

	void Release()
	{
		if (exiting) {
			return;
		}
		DropAll();
		vehicles.clear();
		FreeParked();
		kinds.clear();
		shown.Clear();
		sender.Forget();
	}

	void AtExit()
	{
		if (std::exchange(exiting, true)) {
			return;
		}
		// Kept on purpose, never deleted: a static's destructor would free them after the renderer is gone.
		new auto(std::tuple{ std::move(vehicles), std::move(kinds), std::move(parkedNodes), std::move(parkedWorlds) });
		vehicles.clear();
		kinds.clear();
		FreeParked();
	}

	std::string Describe()
	{
		std::string out = std::format("vehicles: shown={} kinds={} copies={} adds={} lost={} parked={}", vehicles.size(), kinds.size(), copies, adds, lost, parkedNodes.size());
		shown.Each([&](std::uint32_t a_player, std::uint32_t a_base) {
			out += std::format("; player {} told {:08X}", a_player, a_base);
			const auto it = vehicles.find(a_player);
			if (it == vehicles.end() || !it->second.copy) {
				out += " not here";
				return;
			}
			const auto& vehicle = it->second;
			const auto [all, added] = Bodies(vehicle);
			const auto& at = vehicle.copy->world.translate;
			out += std::format(" hung={} solid={} hollow={} bodies={} inWorld={} at=({:.0f},{:.0f},{:.0f})", vehicle.under != nullptr, vehicle.solid.IsSolid(), vehicle.hollow, all, added, at.x, at.y, at.z);
		});
		return out;
	}
}
