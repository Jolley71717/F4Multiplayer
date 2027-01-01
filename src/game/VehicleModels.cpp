#include "game/VehicleModels.h"

#include "MainThread.h"
#include "game/Collisions.h"
#include "game/DrawMatch.h"
#include "game/Emotes.h"
#include "game/Hud.h"
#include "game/IdleFile.h"
#include "game/ModelCopy.h"
#include "game/OpenMenus.h"
#include "game/OwnVehicle.h"
#include "game/PassengerSeat.h"
#include "game/Puppets.h"
#include "game/RemotePlayers.h"
#include "game/RiderStrikes.h"
#include "game/SaveGuard.h"
#include "game/Seats.h"
#include "game/StandInSeat.h"
#include "game/Together.h"
#include "game/UiMainMenuEntry.h"
#include "game/WorkshopCells.h"
#include "net/Session.h"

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
		// - bhkWorld::SetCollisionGroup (+1876930, ID 2277722) puts the group in the high 16 bits of each body's filter (+1877B40, ID
		//   2277741). It takes no lock, unlike the two above: the engine's debris holds the world's write lock around it (+76C9B0, ID
		//   2212061: lock +1873020, ID 2277691; unlock +1873040, ID 2277692; both on the pointer at bhkWorld +60), and so do we.
		//   Two bodies of one group don't touch (+1887D50, ID 2278061), and one of group 0 touches everything.
		// - Actor::GetCurrentCollisionGroup (+C811E0, ID 2229993) says 0 without a character controller.
		constexpr REL::ID WORLD_LOCK{ 2277691 };
		constexpr REL::ID WORLD_UNLOCK{ 2277692 };
		// A stand-in while we have a vehicle of our own, read in 1.11.240: the character controller hangs on no node, so SetCollisionGroup
		// doesn't reach it. The engine sets a controller's group by +18955E0 (its filter's high 16 bits, and those of a list of filters
		// it holds). For the player it does so on three things under the world's write lock (+D5B770): the controller, a second body
		// of the actor's process (middleHigh +58, by the body's own SetCollisionFilterInfo), and the bodies in the 3D.
		constexpr REL::ID CONTROLLER_GROUP{ 2278192 };

		// Sitting at a vertibird's controls, in the game's own archives. Played by its file (IdleFile), as the game's own way into a
		// seat (SnapIntoInteraction) takes furniture in the world, which a copy isn't.
		constexpr const char* DRIVES_FILE = R"(Actors\Character\Animations\Furniture\Vertibird\Pilot\PoseA_Idle1.hkx)";
		constexpr const char* RIDES_FILE = R"(Actors\Character\Animations\Furniture\Chair\Neutral\PoseA_Idle1.hkx)";  // a passenger, as the mod seats its own

		constexpr std::size_t MAX_NODES = 512;  // the largest known has 464
		constexpr std::size_t MAX_KINDS = 32;   // models held at a time: the numbers come from other players' games
		constexpr float         TRAILS_MOST = 512.0f;  // units a body may trail its copy by: further, it is being put somewhere
		constexpr std::uint32_t MOST_ADDS = 20;  // times one copy's bodies are put in again after something else took them out

		// One player's vehicle here.
		struct Vehicle
		{
			std::uint32_t               base = 0;
			RE::NiPointer<RE::NiNode>   copy;
			RE::NiPointer<RE::NiNode>   under;  // the node it hangs from, kept alive by us while it does; null: hung nowhere
			RE::NiPointer<RE::bhkWorld> world;  // the one its bodies are in, kept alive while they are; null: in none
			VehicleRules::Solid         solid;
			VehicleRules::Group         group;
			std::uint32_t               lost = 0;  // times its bodies were found out of the world
			bool                        driving = false;
			bool                        hollow = false;  // one may walk about in it (VehicleRules::WalkedIn)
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
		// A friend's stand-in in theirs.
		struct Driver
		{
			VehicleRules::Sitting sitting;
			VehicleRules::Hips    hips;  // the stand-in's own, in the pose it plays
			VehicleRules::Shift   shift;
			Clock::time_point     lookedAt{};
			bool                  passenger = false;  // of somebody's: another pose, and nobody tells where their hips are
			std::uint32_t         through = 0;  // the stand-in whose collision we took off (NoCollision); 0: none
		};
		std::map<std::uint32_t, Driver>  drivers;  // by player
		std::vector<std::uint32_t>       carried;  // the stand-ins CarryRiders has
		VehicleRide::Sender              rides;     // our own player, on a friend's
		std::uint32_t                    rideTold = 0;  // whose, for the log
		// A friend's stand-in while we have a vehicle of our own: no body of the stand-in's meets it (OwnVehicle).
		struct Guest
		{
			std::uint32_t       player = 0;
			OwnVehicle::Contact controller;
			OwnVehicle::Contact bound;
			OwnVehicle::Contact limbs;
			bool                seen = false;  // this frame
		};
		std::map<std::uint32_t, Guest>   guests;  // by the stand-in's form
		OwnVehicle::Which                which;
		std::uint32_t                    ourVehicle = 0;
		std::uint32_t                    ourGroup = 0;   // the last it had, kept while its 3D is out
		std::uint32_t                    ourFilter = 0;  // the one the log has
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

		// Where a node is drawn. The engine's matrix has a node's own axes one after the other (entry[1] is where its front points), as
		// ObjectShare's has its rows.
		VehicleRules::Pose PoseOf(const RE::NiAVObject& a_node)
		{
			const auto& at = a_node.world.translate;
			const auto& r = a_node.world.rotate.entry;
			return { { at.x, at.y, at.z }, ObjectShare::ToAngles({ ObjectShare::Vec3{ r[0].x, r[0].y, r[0].z }, ObjectShare::Vec3{ r[1].x, r[1].y, r[1].z }, ObjectShare::Vec3{ r[2].x, r[2].y, r[2].z } }) };
		}

		// A reference's place: where its 3D is drawn (a mod may move that first), else its own.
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
				place.pose = PoseOf(*root);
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

		// The world's write lock, held over a SetCollisionGroup. AddObjects and RemoveObjects take it themselves: never within.
		class WorldLock
		{
		public:
			explicit WorldLock(RE::bhkWorld& a_world) :
				world(a_world.GetWorld())
			{
				static REL::Relocation<void (*)(RE::hknpBSWorld*)> lock{ WORLD_LOCK };
				if (world) {
					lock(world);
				}
			}
			~WorldLock()
			{
				static REL::Relocation<void (*)(RE::hknpBSWorld*)> unlock{ WORLD_UNLOCK };
				if (world) {
					unlock(world);
				}
			}
			WorldLock(const WorldLock&) = delete;
			WorldLock& operator=(const WorldLock&) = delete;

			explicit operator bool() const { return world != nullptr; }

		private:
			RE::hknpBSWorld* world;
		};

		void SetGroup(Vehicle& a_vehicle, std::uint32_t a_group)
		{
			const WorldLock lock{ *a_vehicle.world };
			if (lock) {
				RE::bhkWorld::SetCollisionGroup(a_vehicle.copy.get(), a_group, true, true);
			}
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
			bool          convex = true;
			std::uint32_t group = 0;
			std::string   shapes;
			Collisions::ForEach(a_vehicle.copy.get(), [&](RE::bhkNPCollisionObject* a_collision) {
				a_collision->SetMotionType(RE::hknpMotionPropertiesId::Preset::kKeyframed);
				a_collision->flags.flags |= static_cast<std::uint16_t>(RE::bhkNPCollisionObjectBase::Flag::kSyncOnUpdate);
				// hknpShape +10, 16 bits: a convex shape's constructor sets 1, +1337420, ID 2257127, and a composite's 4 without it,
				// +127D9F0, ID 2255992. A car of several convex pieces has 4 as a ferry does, so its size decides too (WalkedIn).
				const auto body = a_collision->GetBody();
				if (body && group == 0) {
					group = body->m_collisionFilterInfo >> 16;  // AddObjects gave it one (+18778B0, ID 2277734)
				}
				if (body && body->m_shape) {
					std::uint16_t flags = 0;
					std::memcpy(&flags, &body->m_shape->m_flags, sizeof(flags));
					shapes += std::format(" {:X}", flags);
					if ((flags & static_cast<std::uint16_t>(RE::hknpShape::FlagsEnum::kIsConvexShape)) == 0) {
						convex = false;
					}
				}
			});
			const auto kind = kinds.find(a_vehicle.base);
			a_vehicle.hollow = kind == kinds.end() || VehicleRules::WalkedIn(kind->second.box, convex);
			a_vehicle.group.Added(group);
			Log(std::format("vehicle {:08X} is solid{}: shape flags{}, group {:X}", a_vehicle.base, a_vehicle.hollow ? ", hollow" : "", shapes, group));
		}

		// Its bodies out of the world, before anything is let go. Frees nothing: the world is still held.
		void GoSoft(Vehicle& a_vehicle)
		{
			if (a_vehicle.world) {
				if (const auto own = a_vehicle.group.Removed()) {
					SetGroup(a_vehicle, *own);
				}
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

		// The body our player stands on: the one under the character controller (Session's SupportOf). Held: the physics step sets it anew.
		RE::NiPointer<RE::bhkNPCollisionObject> SupportBodyOf(RE::PlayerCharacter& a_player)
		{
			const auto process = a_player.currentProcess;
			const auto controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
			return controller ? controller->supportBody : nullptr;
		}

		// ... and its node.
		RE::NiAVObject* SupportOf(RE::PlayerCharacter& a_player)
		{
			const auto body = SupportBodyOf(a_player);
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

		// How far a driven copy's solid body is from where the copy is drawn: the engine moves it there in the next step of the physics, so
		// it trails at speed (8 to 35 units in the first run). Whoever stands on it stands on the body.
		std::array<float, 3> TrailOf(const Vehicle& a_vehicle)
		{
			static std::vector<RE::NiAVObject*> stack;
			std::array<float, 3> out{};
			if (!a_vehicle.world || !a_vehicle.driving) {
				return out;
			}
			Collisions::ForEach(a_vehicle.copy.get(), [&](RE::bhkNPCollisionObject* a_collision) {
				const auto body = a_collision->GetBody();
				const auto node = a_collision->GetSceneGraphObject();
				if (!body || !node) {
					return true;
				}
				const auto& t = body->m_transform.m_translation;
				const auto& at = node->world.translate;
				const std::array<float, 3> trail{ t[0] * RE::HK_TO_BS_SCALE - at.x, t[1] * RE::HK_TO_BS_SCALE - at.y, t[2] * RE::HK_TO_BS_SCALE - at.z };
				if (VehicleRules::Apart(trail, {}) < TRAILS_MOST) {
					out = trail;
				}
				return false;
			}, stack);
			return out;
		}

		// Where our player finds that player's vehicle under their feet, or none while it isn't shown.
		std::optional<VehicleRules::Pose> UnderFeet(std::uint32_t a_player)
		{
			const auto it = vehicles.find(a_player);
			if (it == vehicles.end() || !it->second.copy || !it->second.under) {
				return std::nullopt;
			}
			auto       pose = PoseOf(*it->second.copy);
			const auto trail = TrailOf(it->second);
			for (std::size_t i = 0; i < 3; ++i) {
				pose.position[i] += trail[i];
			}
			return pose;
		}

		// One player's this frame. False: nothing of it is shown.
		bool Show(std::uint32_t a_player, const VehicleRules::View& a_view, RE::Actor* a_driver, RE::PlayerCharacter& a_us, RE::TESObjectCELL& a_here, Clock::time_point a_now)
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
			vehicle.driving = a_view.driving;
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
			if (vehicle.world) {
				if (const auto group = vehicle.group.Next(a_view.driving, a_view.driving && a_driver ? a_driver->GetCurrentCollisionGroup() : 0)) {
					SetGroup(vehicle, *group);
				}
			}
			return true;
		}

		// The filter of the first body under a node that has a group other than a_but, else of one that has that, else of any; none
		// without a body.
		std::optional<std::uint32_t> FilterUnder(RE::NiAVObject* a_root, std::uint32_t a_but = 0)
		{
			static std::vector<RE::NiAVObject*> stack;
			std::optional<std::uint32_t> filter;
			Collisions::ForEach(a_root, [&](RE::bhkNPCollisionObject* a_collision) {
				const auto body = a_collision->GetBody();
				if (!body) {
					return true;
				}
				const auto group = body->m_collisionFilterInfo >> 16;
				const bool other = group != 0 && group != a_but;
				if (other || !filter || *filter >> 16 == 0) {
					filter = body->m_collisionFilterInfo;
				}
				return !other;
			}, stack);
			return filter;
		}

		// Whether the physics moves a body under that node (a driven vehicle; a chair and a parked vehicle aren't moved by it).
		bool PhysicsMoves(RE::NiAVObject* a_root, RE::TESObjectCELL* a_cell)
		{
			static std::vector<RE::NiAVObject*> stack;
			const auto world = a_cell ? a_cell->GetbhkWorld() : nullptr;
			const auto physics = world ? world->GetWorld() : nullptr;
			if (!physics) {
				return false;
			}
			const auto& motions = physics->m_motionManager.m_motions;
			bool        moves = false;
			Collisions::ForEach(a_root, [&](RE::bhkNPCollisionObject* a_collision) {
				const auto    body = a_collision->GetBody();
				std::uint32_t id = 0;
				if (body) {
					std::memcpy(&id, &body->m_motionId, sizeof(id));
				}
				moves = id != 0 && motions.data() && id < static_cast<std::uint32_t>(motions.capacity()) &&
				        static_cast<std::uint32_t>(motions.data()[id].m_motionPropertiesId) == static_cast<std::uint32_t>(RE::hknpMotionPropertiesId::Preset::kDynamic);
				return !moves;
			}, stack);
			return moves;
		}

		// The mod's own vehicle that our player drives or left standing: its reference, 0 for none. Only read.
		std::uint32_t OurVehicle()
		{
			const auto    player = RE::PlayerCharacter::GetSingleton();
			std::uint32_t seated = 0;
			if (player && StandInSeat::InFurniture(static_cast<std::int32_t>(player->DoGetSitSleepState()))) {
				const auto middle = player->currentProcess ? player->currentProcess->middleHigh : nullptr;
				const auto seat = middle ? middle->occupiedFurniture.get() : nullptr;
				if (seat && !seat->IsDeleted() && Seats::IsSeatBase(seat->GetObjectReference()) && PhysicsMoves(seat->Get3D(), seat->GetParentCell())) {
					seated = seat->GetFormID();
				}
			}
			return which.Frame(seated, sender.Ref(), [](std::uint32_t a_ref) {
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
				return ref && !ref->IsDeleted() && !ref->IsDisabled();
			});
		}

		// What a stand-in's three kinds of bodies need this frame, set under one lock.
		void KeepBodies(Guest& a_guest, RE::Actor& a_figure, bool a_apart)
		{
			using Want = OwnVehicle::Contact::Want;
			const auto process = a_figure.currentProcess;
			const auto middle = process ? process->middleHigh : nullptr;
			const auto cell = a_figure.GetParentCell();
			const auto world = cell ? cell->GetbhkWorld() : nullptr;
			if (!middle || !world) {
				return;
			}
			const auto id = a_figure.GetFormID();
			const auto root = a_figure.Get3D();
			const auto controller = middle->charController.get();
			const auto second = middle->poseBound;
			const auto filterOf = [](const RE::hknpBody* a_body) { return a_body ? std::optional<std::uint32_t>{ a_body->m_collisionFilterInfo } : std::nullopt; };
			const auto body1 = controller ? controller->GetBodyImpl() : nullptr;
			const auto body2 = second ? second->GetBody() : nullptr;
			// A friend who drives keeps their own group, as the vehicle they drive here has it: theirs still meets ours, as before.
			const auto it = vehicles.find(a_guest.player);
			const bool drives = it != vehicles.end() && it->second.driving;
			const auto want = !a_apart ? Want::kOwn : drives ? Want::kOff : Want::kGroup;
			const auto body = a_guest.controller.Frame(id, want, ourGroup, filterOf(body1));
			const auto bound = a_guest.bound.Frame(id, want, ourGroup, filterOf(body2));
			// (Its limbs, which shots hit, keep their collision when they can.)
			const auto limbs = a_guest.limbs.Frame(id, a_apart ? Want::kGroup : Want::kOwn, ourGroup, FilterUnder(root, a_apart ? ourGroup : 0));
			if (!body.Any() && !bound.Any() && !limbs.Any()) {
				return;
			}
			const WorldLock lock{ *world };
			if (!lock) {
				return;
			}
			if (body.group) {
				static REL::Relocation<void (*)(RE::bhkCharacterController*, std::uint32_t)> set{ CONTROLLER_GROUP };
				set(controller, *body.group);
			}
			if (body.off) {
				RE::CFilter filter{ body1->m_collisionFilterInfo };
				filter.SetNoCollision(*body.off);
				controller->SetCollisionFilterInfo(filter);
			}
			if (bound.Any()) {
				RE::CFilter filter{ body2->m_collisionFilterInfo };
				if (bound.group) {
					filter.SetSystemGroup(*bound.group);
				}
				if (bound.off) {
					filter.SetNoCollision(*bound.off);
				}
				second->SetCollisionFilterInfo(filter);
			}
			if (limbs.group) {
				RE::bhkWorld::SetCollisionGroup(root, *limbs.group, true, true);
			}
			if (limbs.off) {
				Collisions::ForEach(root, [&](RE::bhkNPCollisionObject* a_collision) {
					if (const auto limb = a_collision->GetBody()) {
						RE::CFilter filter{ limb->m_collisionFilterInfo };
						filter.SetNoCollision(*limbs.off);
						a_collision->SetCollisionFilterInfo(filter);
					}
				});
			}
		}

		// Every friend's stand-in, wherever it is, has no body that meets our own vehicle, as long as we have one. After RemotePlayers::Update
		// placed the new ones and said where each goes, and before the engine moves them there.
		void KeepApart()
		{
			if (Hud::LoadingScreenUp()) {
				return;
			}
			if (const auto now = OurVehicle(); std::exchange(ourVehicle, now) != now) {
				Log(now ? std::format("our own vehicle is {:08X}: no friend's stand-in meets it", now) : std::string{ "our own vehicle is gone: the friends' stand-ins have their own collision again" });
				ourGroup = 0;
				ourFilter = 0;
			}
			if (ourVehicle == 0 && guests.empty()) {
				return;
			}
			const auto ref = ourVehicle != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(ourVehicle) : nullptr;
			if (const auto filter = ref ? FilterUnder(ref->Get3D()) : std::nullopt) {
				ourGroup = *filter >> 16;
				if (std::exchange(ourFilter, *filter) != *filter) {
					// (Two bodies of one group are kept apart unless both have bit 15 or both are of a character's layers, 8, 32 or 33.)
					Log(std::format("our own vehicle's filter is {:08X} (group {:X}, layer {}, bit 15 {}){}", *filter, ourGroup, *filter & 0x7F, (*filter >> 15) & 1,
						ourGroup ? "" : ": no group, so the friends' stand-ins have their collision taken off"));
				}
			}
			for (auto& [id, guest] : guests) {
				guest.seen = false;
			}
			RemotePlayers::EachStandIn([&](std::uint32_t a_player, RE::Actor& a_figure) {
				const auto it = ourVehicle != 0 ? guests.try_emplace(a_figure.GetFormID()).first : guests.find(a_figure.GetFormID());
				if (it != guests.end()) {
					it->second.player = a_player;
					it->second.seen = true;
					KeepBodies(it->second, a_figure, ourVehicle != 0);
				}
			});
			std::erase_if(guests, [&](const auto& a_entry) { return !a_entry.second.seen || ourVehicle == 0; });
		}

		// Their own back, as the session ends.
		void LetGuestsGo()
		{
			RemotePlayers::EachStandIn([](std::uint32_t, RE::Actor& a_figure) {
				if (const auto it = guests.find(a_figure.GetFormID()); it != guests.end()) {
					KeepBodies(it->second, a_figure, false);
				}
			});
			guests.clear();
		}

		// Where the hips of whoever's 3D that is are from its root, in the root's own axes (right, ahead, up). From the root, not
		// from the reference's place: the two are a frame apart, which is 30 units at speed.
		std::optional<std::array<float, 3>> HipsFrom(RE::NiAVObject* a_root)
		{
			static const RE::BSFixedString PELVIS{ "Pelvis" };
			const auto                     hips = a_root ? a_root->GetObjectByName(PELVIS) : nullptr;
			if (!hips) {
				return std::nullopt;
			}
			const auto  away = hips->world.translate - a_root->world.translate;
			const auto& axes = a_root->world.rotate.entry;  // [axis]: where that axis of its own points (Place)
			std::array<float, 3> out{};
			for (std::size_t i = 0; i < 3; ++i) {
				out[i] = axes[i].x * away.x + axes[i].y * away.y + axes[i].z * away.z;
			}
			return out;
		}

		// The game's own switch for one reference's collision (the console's tcl on it: +4F4300, ID 2200734; asked by +4F4340, ID
		// 2200735): a bit of what it has while loaded, never saved. The movement step (+CAB070, ID 2230460) then puts the actor
		// where its step says and leaves out Actor_Move, which ends by putting it where its character controller stands.
		constexpr std::uint16_t NO_COLLISION = 0x800;

		void NoCollision(RE::Actor& a_figure, bool a_on)
		{
			if (const auto loaded = a_figure.loadedData) {
				loaded->flags = static_cast<std::uint16_t>(a_on ? loaded->flags | NO_COLLISION : loaded->flags & ~NO_COLLISION);
			}
		}

		// The character controller keeps the speed its last step gave it (+1896010, ID 2278207: cachedLinearVelocity, and outVelocity,
		// the same in Havok's units), and that step (in Actor_Move) is left out with the collision off. But at every step of the
		// physics it is given outVelocity again (IntegrateStepImpl, virtual 3C: +18B7130, ID 2278565, and +18BB2B0, ID 2278678). So one
		// that fell at its last step, its feet over the road on a motorcycle's seat, falls on at that speed between our frames, though
		// Actor::SetPosition stops its body each time. All three are set to nothing.
		void Still(RE::Actor& a_figure)
		{
			const auto process = a_figure.currentProcess;
			if (const auto controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr) {
				static_assert(offsetof(RE::bhkCharacterController, outVelocity) == 0x160);
				static_assert(offsetof(RE::bhkCharacterController, cachedLinearVelocity) == 0x250);
				controller->outVelocity = {};
				controller->cachedLinearVelocity = {};
				controller->SetLinearVelocityImpl(RE::hkVector4f{});
			}
		}

		// The driver's stand-in sits in it, or gets up. a_shown: they drive, and their vehicle is drawn here.
		// a_told: where their hips belong, from their place as they face, when that is known.
		void Seat(std::uint32_t a_player, const RemotePlayers::Driver& a_driver, bool a_shown, bool a_passenger, const std::optional<std::array<float, 3>>& a_told, Clock::time_point a_now)
		{
			const auto it = a_shown ? drivers.try_emplace(a_player).first : drivers.find(a_player);
			if (it == drivers.end()) {
				return;
			}
			if (a_shown && std::exchange(it->second.passenger, a_passenger) != a_passenger) {
				a_shown = false;  // from the one into the other: up first
				it->second.passenger = !a_passenger;
				if (it->second.sitting.Idle()) {
					it->second.passenger = a_passenger;
					a_shown = true;
				}
			}
			const bool passenger = it->second.passenger;
			auto&      sitting = it->second.sitting;
			auto&      hips = it->second.hips;
			const auto figure = a_driver.figure.get();
			const auto root = figure ? figure->Get3D() : nullptr;
			if (!sitting.Sits() || !root) {
				hips.Forget();
			} else if (a_now - it->second.lookedAt >= std::chrono::milliseconds(100)) {
				it->second.lookedAt = a_now;
				hips.Look(HipsFrom(root), a_now);
			}
			const auto& rest = hips.Rest();
			const auto  high = rest && root && root->world.scale > 0.0f ? std::optional{ (*rest)[2] / root->world.scale } : std::nullopt;
			const bool  armed = figure && DrawMatch::StateOf(std::to_underlying(static_cast<const RE::ActorState&>(*figure).weaponState)) != DrawMatch::State::kSheathed;
			// (Not from hips that show another pose: it would sink or float while that is put right.)
			it->second.shift.Frame(a_told, high && *high <= VehicleRules::Sitting::SITS_BELOW ? rest : std::nullopt, a_now, passenger ? VehicleRules::RIDER_UP_MOST : VehicleRules::SHIFT_UP_MOST);
			const int retakes = sitting.Retakes();
			switch (sitting.Frame({ .figure = figure ? figure->GetFormID() : 0,
									  .drives = a_shown,
									  .able = a_driver.able,
									  .lingers = figure && !Emotes::On(a_player) && IdleFile::Lingers(figure),
									  .armed = armed,
									  .hips = high },
				a_now)) {
			case VehicleRules::Sitting::Do::kPlay:
				{
					Together::OnFriendRides(a_player);  // a hug or an emote of theirs ends first, so no later stop of it ends this
					const auto said = IdleFile::Play(figure, passenger ? RIDES_FILE : DRIVES_FILE, true);
					sitting.Asked(said.starts_with("asked"), a_now);
					Log(std::format("player {}'s stand-in sits in {} vehicle: {}", a_player, passenger ? "a friend's" : "their", said));
					break;
				}
			case VehicleRules::Sitting::Do::kStop:
				Log(std::format("player {}'s stand-in {}: {}", a_player,
					sitting.Retakes() > retakes ? std::format("is in another pose (hips {:.0f} over its feet), which is asked for once more", high.value_or(0.0f)) : std::string{ "gets up" }, IdleFile::Stop(figure)));
				break;
			case VehicleRules::Sitting::Do::kNothing:
				break;
			}
			// Seated, its feet are in the car's floor or under the road, and its character controller was pushed up from there while we
			// put it back down: it hopped 7 to 13 units on the seat. Set each frame, as a new 3D starts without it; taken off the frame
			// it gets up.
			if (figure && sitting.Sits()) {
				NoCollision(*figure, true);
				Still(*figure);
				it->second.through = figure->GetFormID();
			} else if (figure && it->second.through == figure->GetFormID()) {
				NoCollision(*figure, false);
				it->second.through = 0;
			}
			if (!a_shown && (sitting.Idle() || !figure)) {
				drivers.erase(it);
			}
		}

		// A stand-in that rides on a friend's vehicle is put on its place each frame, and the copy under its feet is solid: the engine carried
		// it on as well, and it was drawn up to 101 units ahead at full gas. So no collision for it meanwhile, as for the driver's.
		void CarryRiders()
		{
			static std::vector<std::uint32_t> now;
			now.clear();
			for (const auto& figure : RemotePlayers::RidersOnFriends()) {
				NoCollision(*figure, true);
				Still(*figure);
				now.push_back(figure->GetFormID());
			}
			for (const auto id : carried) {
				const bool seated = std::ranges::any_of(drivers, [&](const auto& a_entry) { return a_entry.second.through == id; });
				if (std::ranges::find(now, id) != now.end() || seated) {
					continue;
				}
				if (const auto figure = SaveGuard::LookUp<RE::Actor>(id)) {
					NoCollision(*figure, false);
				}
			}
			carried = now;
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
			if (seat && !seat->IsDeleted() && seat->GetFormID() != PassengerSeat::Chair() && Seats::IsSeatBase(seat->GetObjectReference())) {
				if (const auto place = PlaceOf(*seat)) {
					seated = VehicleRules::Seated{ .ref = seat->GetFormID(), .base = seat->GetObjectReference()->GetFormID(), .place = *place, .player = a_at };
					// In first person nobody sees our body, and its bones needn't be in the pose others would see.
					const auto camera = RE::PlayerCamera::GetSingleton();
					if (camera && !camera->QCameraEquals(RE::CameraStates::kFirstPerson) && !camera->QCameraEquals(RE::CameraStates::kIronSights)) {
						seated->hips = HipsFrom(a_player.Get3D(false));
					}
				}
			}
		}
		const auto left = [](std::uint32_t a_ref) -> std::optional<VehicleRules::Place> {
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
			return ref && !ref->IsDeleted() && !ref->IsDisabled() ? PlaceOf(*ref) : std::nullopt;
		};
		auto said = sender.Frame(seated, left, Clock::now());
		if (said.state) {  // our passengers' stand-ins sit as we do
			PassengerSeat::DriverSits(sender.Base(), { said.state->offset, said.state->rotation }, sender.HipsTold());
		}
		return said;
	}

	std::optional<VehicleRide::Sender::Said> SayRide(RE::PlayerCharacter& a_player, const std::array<float, 3>& a_at)
	{
		if (vehicles.empty() || StandInSeat::InFurniture(static_cast<std::int32_t>(a_player.DoGetSitSleepState()))) {
			rides.Drop();
			rideTold = 0;
			return std::nullopt;
		}
		const auto    body = SupportBodyOf(a_player);
		const auto    node = body ? body->GetSceneGraphObject() : nullptr;
		std::uint32_t driver = 0;
		if (node) {
			for (const auto& [player, vehicle] : vehicles) {
				if (vehicle.copy && Holds(vehicle, node)) {
					driver = player;
					break;
				}
			}
		}
		auto       said = rides.Sample(driver, body && driver == 0, UnderFeet, a_at, Clock::now());
		const auto now = said ? said->ride.driver : 0;
		if (const auto was = std::exchange(rideTold, now); was != now) {
			Log(now ? std::format("our player stands on player {}'s vehicle, at ({:.0f},{:.0f},{:.0f}) on it", now, said->ride.at[0], said->ride.at[1], said->ride.at[2]) :
			          std::format("our player stands on player {}'s vehicle no more", was));
		}
		return said;
	}

	std::optional<VehicleRules::Place> PlaceNow(std::uint32_t a_playerId, bool a_ours, const RemotePlayers::Driver& a_driver)
	{
		if (a_ours) {
			// The one no stand-in meets (KeepApart), and no other: riding only puts them there.
			const auto ref = ourVehicle != 0 && sender.Ref() == ourVehicle ? SaveGuard::LookUp<RE::TESObjectREFR>(ourVehicle) : nullptr;
			return ref && !ref->IsDeleted() && !ref->IsDisabled() ? PlaceOf(*ref) : std::nullopt;
		}
		const auto view = shown.Now(a_playerId, a_driver.drawn, a_driver.loading, Clock::now());
		return view && !(view->driving && a_driver.placeless) ? std::optional{ view->place } : std::nullopt;
	}

	void EachShown(const std::function<void(std::uint32_t, std::uint32_t, const VehicleRules::Pose&)>& a_each)
	{
		for (const auto& [player, vehicle] : vehicles) {
			if (vehicle.copy && vehicle.under) {
				a_each(player, vehicle.base, PoseOf(*vehicle.copy));
			}
		}
	}

	std::optional<VehicleRules::Box> BoxOf(std::uint32_t a_base)
	{
		const auto it = kinds.find(a_base);
		return it != kinds.end() && it->second.model ? std::optional{ it->second.box } : std::nullopt;
	}

	void Hear(const Protocol::Vehicle& a_word)
	{
		shown.Hear(a_word, Clock::now());
	}

	void OnPlayerLeft(std::uint32_t a_playerId)
	{
		shown.Left(a_playerId);  // the next Frame takes it off
	}

	bool Sits(std::uint32_t a_playerId)
	{
		const auto it = drivers.find(a_playerId);
		return it != drivers.end() && it->second.sitting.Sits();
	}

	bool SitsInOne(std::uint32_t a_figure)
	{
		return a_figure != 0 && std::ranges::any_of(drivers, [&](const auto& a_entry) { return a_entry.second.sitting.Sits() && a_entry.second.through == a_figure; });
	}

	bool Shows(std::uint32_t a_playerId, std::uint32_t a_base)
	{
		const auto it = vehicles.find(a_playerId);
		return it != vehicles.end() && it->second.under && it->second.base == a_base;
	}

	std::array<float, 3> ShiftOf(std::uint32_t a_playerId)
	{
		const auto it = drivers.find(a_playerId);
		return it != drivers.end() ? it->second.shift.Now() : std::array<float, 3>{};
	}

	void Frame()
	{
		if (exiting) {
			return;
		}
		KeepApart();
		RiderStrikes::Now(RemotePlayers::RidersOnOurs());
		CarryRiders();
		static std::vector<std::uint32_t> players;  // (kept, so a frame with no vehicle allocates nothing)
		players.clear();
		shown.Each([](std::uint32_t a_player, std::uint32_t) { players.push_back(a_player); });
		const auto passengers = RemotePlayers::Passengers();
		for (const auto& passenger : passengers) {
			if (std::ranges::find(players, passenger.id) == players.end()) {
				players.push_back(passenger.id);
			}
		}
		for (const auto& [player, driver] : drivers) {  // who left theirs, until they are up
			if (std::ranges::find(players, player) == players.end()) {
				players.push_back(player);
			}
		}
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
			const bool shows = view && !(view->driving && driver.placeless) && Show(id, *view, driver.figure.get(), *player, *here, now);
			if (shows) {
				seen.insert(id);
			}
			const auto it = shows ? vehicles.find(id) : vehicles.end();
			const bool drives = shows && view->driving && it != vehicles.end() && it->second.under;
			const auto passenger = drives ? passengers.end() : std::ranges::find(passengers, id, &RemotePlayers::Passenger::id);
			auto told = shown.HipsOf(id);
			if (drives && driver.drawn && driver.drawn->vehicle) {
				const VehicleRules::Pose at{ driver.drawn->vehicle->offset, driver.drawn->vehicle->rotation };
				PassengerSeat::DriverSits(view->base, at, told);
				if (!told) {  // they have only driven in first person
					told = PassengerSeat::DriverHips(view->base, at);
				}
			}
			if (passenger != passengers.end()) {
				const auto in = vehicles.find(passenger->ride.driver);
				const auto base = passenger->ride.driver == Session::LocalId() ? sender.Base() : in != vehicles.end() ? in->second.base : 0;
				told = PassengerSeat::HipsIn(base);
			}
			Seat(id, driver, drives || (passenger != passengers.end() && passenger->onIt), passenger != passengers.end(), told, now);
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
		drivers.clear();  // the stand-ins of the world before are gone
		guests.clear();
		which = {};
		ourVehicle = 0;
		rides.Drop();
		RiderStrikes::Now({});
		FreeParked();
		sender.Loaded();
	}

	void Release()
	{
		if (exiting) {
			return;
		}
		DropAll();
		LetGuestsGo();
		which = {};
		ourVehicle = 0;
		rides.Drop();
		RiderStrikes::Now({});
		vehicles.clear();
		FreeParked();
		kinds.clear();
		drivers.clear();  // (their stand-ins go with the session too)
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
			const auto shift = ShiftOf(a_player);
			const auto trail = TrailOf(vehicle);
			out += std::format(" trail=({:.0f},{:.0f},{:.0f})", trail[0], trail[1], trail[2]);
			out += std::format(" hung={} solid={} hollow={} group={:X} sits={} shift=({:.0f},{:.0f},{:.0f}) bodies={} inWorld={} at=({:.0f},{:.0f},{:.0f})", vehicle.under != nullptr, vehicle.solid.IsSolid(), vehicle.hollow, vehicle.group.Has(), Sits(a_player), shift[0], shift[1], shift[2], all, added, at.x, at.y, at.z);
			if (const auto figure = RemotePlayers::DriverOf(a_player).figure) {
				const auto pushes = Puppets::PushesOf(figure.get());
				const auto put = Puppets::LastPut(figure.get());
				out += std::format(" z={:.1f} put={:.1f} kept={} push={:.1f}", figure->data.location.z, put ? put->position.z : 0.0f, pushes.kept, pushes.up);
			}
		});
		if (rideTold != 0) {
			out += std::format("; our player rides on player {}'s", rideTold);
		}
		out += RemotePlayers::DescribeRiders();
		out += "; " + RiderStrikes::Describe();
		RemotePlayers::EachStandIn([&](std::uint32_t a_player, RE::Actor& a_figure) {
			const auto it = guests.find(a_figure.GetFormID());
			if (it == guests.end()) {
				return;
			}
			const auto process = a_figure.currentProcess;
			const auto middle = process ? process->middleHigh : nullptr;
			const auto controller = middle ? middle->charController.get() : nullptr;
			const auto bound = middle ? middle->poseBound : nullptr;
			const auto body1 = controller ? controller->GetBodyImpl() : nullptr;
			const auto body2 = bound ? bound->GetBody() : nullptr;
			out += std::format("; player {}'s {:08X} is kept off ours: filters controller={:08X} second={:08X} limbs={:08X}", a_player, a_figure.GetFormID(), body1 ? body1->m_collisionFilterInfo : 0,
				body2 ? body2->m_collisionFilterInfo : 0, FilterUnder(a_figure.Get3D(), ourGroup).value_or(0));
		});
		out += std::format("; ours: {:08X} group={:X}", ourVehicle, ourGroup);
		return out;
	}

	std::string DescribeOurs()
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto middle = player && player->currentProcess ? player->currentProcess->middleHigh : nullptr;
		const bool sits = player && StandInSeat::InFurniture(static_cast<std::int32_t>(player->DoGetSitSleepState()));
		auto       ref = sits && middle ? middle->occupiedFurniture.get() : nullptr;
		if (!ref && sender.Ref() != 0) {
			ref = RE::NiPointer<RE::TESObjectREFR>{ SaveGuard::LookUp<RE::TESObjectREFR>(sender.Ref()) };
		}
		const auto root = ref && !ref->IsDeleted() ? ref->Get3D() : nullptr;
		const auto cell = root ? ref->GetParentCell() : nullptr;
		const auto world = cell ? cell->GetbhkWorld() : nullptr;
		if (!world) {
			return "error: our player drives no vehicle and left none standing (with its 3D in)";
		}
		std::string out = std::format("vehiclebody: {:08X} base {:08X}, our player {}", ref->GetFormID(), ref->GetObjectReference() ? ref->GetObjectReference()->GetFormID() : 0, sits ? "in it" : "out of it");
		// (To set a drive with somebody on the roof beside one without.)
		const auto pose = PoseOf(*root);
		out += std::format(", at ({:.1f},{:.1f},{:.1f}) turned ({:.3f},{:.3f},{:.3f})", pose.position[0], pose.position[1], pose.position[2], pose.rotation[0], pose.rotation[1], pose.rotation[2]);
		const auto physics = world->GetWorld();
		if (!physics) {
			return "error: the cell has no physics world";
		}
		const auto& motions = physics->m_motionManager.m_motions;
		int         bodies = 0;
		Collisions::ForEach(root, [&](RE::bhkNPCollisionObject* a_collision) {
			const auto body = a_collision->GetBody();
			if (!body) {
				out += std::format("; body {}: not in the world", bodies++);
				return;
			}
			const auto filter = body->m_collisionFilterInfo;
			out += std::format("; body {}: layer={} group={:X}", bodies++, filter & 0x7F, filter >> 16);
			std::uint32_t id = 0;
			std::memcpy(&id, &body->m_motionId, sizeof(id));
			if (id == 0) {
				out += " motion=static";  // the world's own, which nothing moves
				return;
			}
			if (!motions.data() || id >= static_cast<std::uint32_t>(motions.capacity())) {
				out += std::format(" motion={} (unknown)", id);
				return;
			}
			const auto& motion = motions.data()[id];
			const float inverse = motion.GetInverseMass();
			// The preset (1 dynamic, 2 keyframed); a keyframed one has no mass of its own while it is so.
			out += std::format(" type={} mass={}", motion.m_motionPropertiesId, inverse > 0.0f ? std::format("{:.1f}", 1.0f / inverse) : std::string{ "none (inverse 0)" });
			const auto& speed = motion.m_linearVelocity;
			out += std::format(" speed={:.1f}", std::hypot(speed.x, speed.y, speed.z) * RE::HK_TO_BS_SCALE);
		});
		return bodies != 0 ? out : out + "; no bodies";
	}
}
