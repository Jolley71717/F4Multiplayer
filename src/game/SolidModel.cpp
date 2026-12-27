#include "game/SolidModel.h"

#include "game/GameStop.h"
#include "game/Hud.h"
#include "game/ModelCopy.h"
#include "game/PlacingRules.h"
#include "game/SolidPath.h"
#include "game/WorkshopCells.h"

#include <charconv>
#include <thread>

namespace SolidModel
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		// As PlacingPreview has them (PlacingPreview.cpp): the cell's node for things without a reference, and the visibility table.
		constexpr REL::ID CELL_DYNAMIC_NODE{ 2200580 };
		constexpr REL::ID KEEP_VISIBLE{ 2317373 };
		constexpr REL::ID KEEP_VISIBLE_END{ 2317374 };
		constexpr REL::ID VISIBILITY_DATA{ 4796381 };

		constexpr float       LOOK_UP = 400.0f;     // the ground is looked for from this far above the last found
		constexpr float       LOOK_DOWN = 1200.0f;  // to this far below it
		constexpr std::size_t LOOKS_A_FRAME = 8;
		constexpr int         MAX_WAITS = 600;      // frames the engine's picks may be busy before the path is given up
		constexpr float       MAX_FRAME = 0.1f;     // s: a longer frame moves it no further than this
		constexpr std::size_t MAX_LINES = 60000;

		struct Model
		{
			std::uint32_t                base = 0;
			std::string                  path;
			RE::NiPointer<RE::NiNode>    copy;
			RE::NiPointer<RE::NiNode>    under;  // null: hung nowhere
			RE::NiPointer<RE::bhkWorldM> world;  // held while the body is in it, so it can't go first
			std::vector<RE::bhkNPCollisionObject*> bodies;  // the copy's own, alive as long as it is
		};

		Model              model;
		std::vector<Model> parked;  // let go of by DropAll, which may run off the main thread: freed by the next Frame or Release

		std::uint32_t      place = 0;  // the interior or the worldspace it was put in: shown nowhere else
		SolidPath::Path    path;
		std::vector<float> ground;  // looked up already
		float              groundZ = 0;  // the last found
		bool               ready = false;  // the whole path's ground is known
		int                waits = 0;
		float              time = 0.0f;
		Clock::time_point  lastFrame{};
		SolidPath::Pose    pose;

		std::thread::id mainThread;  // Frame's

		bool        exiting = false;
		bool        watch = true;
		std::size_t lines = 0;

		struct Counts
		{
			std::uint32_t frames = 0;
			std::uint32_t added = 0;      // times the body was put in the physics
			std::uint32_t lost = 0;       // times it was found gone from there without us
			std::uint32_t hangs = 0;
			std::uint32_t onIt = 0;       // frames our player stood on it
			std::uint32_t bumped = 0;     // frames it was what our player last bumped
			float         hpLow = 1e9f;
			float         hpFirst = -1.0f;
			float         playerFast = 0.0f;  // our player's fastest
			float         gapMost = 0.0f;     // between the drawn model and its body
		};
		Counts counts;

		RE::NiNode* DynamicNode(RE::TESObjectCELL* a_cell)
		{
			using func_t = RE::NiNode* (*)(RE::TESObjectCELL*);
			static REL::Relocation<func_t> get{ CELL_DYNAMIC_NODE };
			return a_cell && a_cell->IsAttached() && a_cell->loadedData && a_cell->loadedData->cell3D ? get(a_cell) : nullptr;
		}

		// The loaded cell that holds the spot: the interior we are in, or the grid's cell there.
		RE::TESObjectCELL* CellAt(RE::TESObjectCELL& a_here, float a_x, float a_y)
		{
			if (a_here.IsInterior()) {
				return &a_here;
			}
			const auto tes = RE::TES::GetSingleton();
			const auto grid = tes ? tes->gridCells : nullptr;
			if (!grid) {
				return nullptr;
			}
			const auto x = WorkshopCells::Grid(a_x);
			const auto y = WorkshopCells::Grid(a_y);
			for (std::uint32_t i = 0; i < grid->dimension; ++i) {
				for (std::uint32_t j = 0; j < grid->dimension; ++j) {
					const auto gridCell = grid->Get(i, j);
					const auto cell = gridCell ? gridCell->cell : nullptr;
					const auto exterior = cell && cell->IsAttached() ? cell->cellData.exterior : nullptr;
					if (exterior && exterior->cellX == x && exterior->cellY == y) {
						return cell;
					}
				}
			}
			return nullptr;
		}

		std::uint32_t PlaceOf(const RE::TESObjectCELL& a_here)
		{
			return a_here.IsInterior() ? a_here.GetFormID() : a_here.worldSpace ? a_here.worldSpace->GetFormID() : 0;
		}

		void KeepVisible(REL::ID a_call, RE::NiNode* a_copy)
		{
			using func_t = void (*)(void*, RE::NiAVObject*);
			static REL::Relocation<void**> data{ VISIBILITY_DATA };
			if (*data) {
				REL::Relocation<func_t>{ a_call }(*data, a_copy);
			}
		}

		bool InWorld(const Model& a_model)
		{
			if (!a_model.world || a_model.bodies.empty()) {
				return false;
			}
			return std::ranges::all_of(a_model.bodies, [&](RE::bhkNPCollisionObject* a_body) {
				RE::hknpBodyId id{};
				a_body->GetBodyId(id);
				std::uint32_t raw = 0;
				std::memcpy(&raw, &id, sizeof(raw));
				return raw != 0x7FFFFFFF && a_model.world->IsBodyAdded(id);
			});
		}

		// Out of the physics. Always before the model is taken off the 3D or let go.
		void OutOfWorld(Model& a_model)
		{
			if (a_model.world) {
				RE::bhkWorld::RemoveObjects(a_model.copy.get(), true, true);
				a_model.world.reset();
			}
		}

		void Unhang(Model& a_model)
		{
			if (!a_model.under) {
				return;
			}
			KeepVisible(KEEP_VISIBLE_END, a_model.copy.get());
			if (a_model.copy->parent == a_model.under.get()) {
				a_model.under->DetachChild(a_model.copy.get());
			}
			a_model.under.reset();
		}

		void TakeOff(Model& a_model)
		{
			if (a_model.copy) {
				OutOfWorld(a_model);
				Unhang(a_model);
			}
		}

		bool Hang(Model& a_model, RE::NiNode* a_under)
		{
			a_under->AttachChild(a_model.copy.get(), true);
			if (a_model.copy->parent != a_under) {
				return false;
			}
			KeepVisible(KEEP_VISIBLE, a_model.copy.get());
			a_model.under = RE::NiPointer<RE::NiNode>{ a_under };
			++counts.hangs;
			return true;
		}

		// Its place first, then its body into the physics there, held by its place and not by weight.
		void IntoWorld(Model& a_model, RE::bhkWorldM* a_world)
		{
			a_model.world = RE::NiPointer<RE::bhkWorldM>{ a_world };
			const bool added = a_world->AddObjects(a_model.copy.get(), true, true, 0, true, nullptr);
			for (const auto body : a_model.bodies) {
				body->SetMotionType(RE::hknpMotionPropertiesId::Preset::kKeyframed);
				body->flags.flags |= std::to_underlying(RE::bhkNPCollisionObjectBase::Flag::kSyncOnUpdate);
			}
			++counts.added;
			REX::INFO("SolidModel: body in the physics: call={} inWorld={} bodies={}", added, InWorld(a_model), a_model.bodies.size());
		}

		void Place(RE::NiNode& a_copy)
		{
			const auto turn = PlacingRules::MatrixOf(pose.angles);
			for (std::size_t row = 0; row < 3; ++row) {
				for (std::size_t column = 0; column < 3; ++column) {
					a_copy.local.rotate.entry[row][column] = turn[row][column];
				}
			}
			a_copy.local.translate = { pose.position[0], pose.position[1], pose.position[2] };
			a_copy.local.scale = 1.0f;
			a_copy.fadeAmount = 1.0f;
		}

		enum class Look
		{
			kFound,
			kNothing,
			kLater,
		};

		bool OurBody(std::uint32_t a_id)
		{
			return model.world && std::ranges::any_of(model.bodies, [&](RE::bhkNPCollisionObject* a_body) {
				RE::hknpBodyId id{};
				a_body->GetBodyId(id);
				return id.m_value == a_id;
			});
		}

		// The ground under a spot: the first thing that holds a body up. Where the model itself stands on it: the height it stands at.
		Look GroundAt(RE::TESObjectCELL& a_here, float a_x, float a_y, float& a_z)
		{
			const auto cell = CellAt(a_here, a_x, a_y);
			if (!cell || !cell->GetbhkWorld()) {
				return Look::kNothing;
			}
			const float bottom = a_z - LOOK_DOWN;
			float       top = a_z + LOOK_UP;
			for (int i = 0; i < 8 && top > bottom; ++i) {
				RE::bhkPickData pick;
				pick.SetStartEnd(RE::NiPoint3{ a_x, a_y, top }, RE::NiPoint3{ a_x, a_y, bottom });
				pick.castQuery.m_filterData.m_collisionFilterInfo = static_cast<std::uint32_t>(RE::COL_LAYER::kCharController);
				static_cast<void>(cell->Pick(pick));
				if (pick.pickFailed) {
					return Look::kLater;
				}
				if (!pick.HasHit()) {
					return Look::kNothing;
				}
				const float fraction = pick.GetHitFraction();
				if (!std::isfinite(fraction)) {
					return Look::kLater;
				}
				if (OurBody(pick.result.hitBodyInfo.bodyId.m_value)) {
					a_z = pose.position[2];
					return Look::kFound;
				}
				const float hit = top + (bottom - top) * std::clamp(fraction, 0.0f, 1.0f);
				switch (pick.result.hitBodyInfo.shapeCollisionFilterInfo.val().GetCollisionLayer()) {
				case RE::COL_LAYER::kStatic:
				case RE::COL_LAYER::kAnimStatic:
				case RE::COL_LAYER::kTerrain:
				case RE::COL_LAYER::kGround:
					a_z = hit;
					return Look::kFound;
				default:
					top = hit - 1.0f;  // a trigger, a person, a branch: on past it
				}
			}
			return Look::kNothing;
		}

		void Start(const SolidPath::Path& a_path, float a_z)
		{
			path = a_path;
			ground.clear();
			groundZ = a_z;
			ready = false;
			waits = 0;
			time = 0.0f;
		}

		// A few looks a frame, as the engine gives picks only so much time in one.
		void LookOn(RE::TESObjectCELL& a_here)
		{
			const auto wanted = SolidPath::Looks(path);
			for (std::size_t i = 0; i < LOOKS_A_FRAME && ground.size() < wanted; ++i) {
				const auto spot = SolidPath::SpotAt(path, SolidPath::WayOf(path, ground.size()));
				switch (GroundAt(a_here, spot.x, spot.y, groundZ)) {
				case Look::kLater:
					if (++waits > MAX_WAITS) {
						REX::WARN("SolidModel: the ground could not be looked up in {} frames: the last known height is used", MAX_WAITS);
						break;
					}
					return;
				case Look::kNothing:
					REX::WARN("SolidModel: no ground found at ({:.0f}, {:.0f}), {} along: the last height is used", spot.x, spot.y, ground.size());
					break;
				case Look::kFound:
					break;
				}
				ground.push_back(groundZ);
			}
			if (ground.size() >= wanted) {
				const auto [low, high] = std::ranges::minmax(ground);
				SolidPath::Smooth(path, ground);
				ready = true;
				REX::INFO("SolidModel: the way is known: {} looks, from {:.0f} to {:.0f} high", ground.size(), low, high);
			}
		}

		float HealthOf(RE::Actor& a_actor)
		{
			const auto values = RE::ActorValue::GetSingleton();
			return values && values->health ? static_cast<RE::ActorValueOwner&>(a_actor).GetActorValue(*values->health) : -1.0f;
		}

		bool Ours(const RE::bhkNPCollisionObject* a_body)
		{
			return a_body && std::ranges::find(model.bodies, a_body) != model.bodies.end();
		}

		void Note(RE::PlayerCharacter& a_player, float a_frame)
		{
			++counts.frames;
			const auto&  at = a_player.data.location;
			RE::NiPoint3 speed;
			a_player.GetLinearVelocity(speed);
			const float fast = std::sqrt(speed.x * speed.x + speed.y * speed.y + speed.z * speed.z);
			const float health = HealthOf(a_player);
			const auto  process = a_player.currentProcess;
			const auto  controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
			const bool  onIt = controller && Ours(controller->supportBody.get());
			const bool  bumped = controller && Ours(controller->bumpedBody.get());
			float       gap = -1.0f;
			if (const auto body = InWorld(model) ? model.bodies.front()->GetBody() : nullptr) {
				const auto& t = body->m_transform.m_translation;
				const auto& w = model.bodies.front()->sceneObject->world.translate;
				gap = std::hypot(t[0] * RE::HK_TO_BS_SCALE - w.x, t[1] * RE::HK_TO_BS_SCALE - w.y, t[2] * RE::HK_TO_BS_SCALE - w.z);
				counts.gapMost = std::max(counts.gapMost, gap);
			}
			counts.onIt += onIt;
			counts.bumped += bumped;
			counts.hpFirst = counts.hpFirst < 0.0f ? health : counts.hpFirst;
			counts.hpLow = std::min(counts.hpLow, health);
			counts.playerFast = std::max(counts.playerFast, fast);
			if (!watch || lines >= MAX_LINES) {
				return;
			}
			++lines;
			const auto from = SolidPath::Within(pose, { at.x, at.y, at.z });
			REX::INFO("SolidModel: t={:.2f} dt={:.3f} at=({:.0f},{:.0f},{:.0f}) v={:.0f} gap={:.1f} player=({:.0f},{:.0f},{:.0f}) from=({:.0f},{:.0f},{:.0f}) pv=({:.0f},{:.0f},{:.0f}) hp={:.1f} on={} bumped={}",
				time, a_frame, pose.position[0], pose.position[1], pose.position[2], pose.speed, gap, at.x, at.y, at.z, from[0], from[1], from[2], speed.x, speed.y, speed.z, health, onIt, bumped);
		}

		std::optional<float> Number(std::string_view a_text)
		{
			float value = 0.0f;
			const auto [end, error] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value);
			return error == std::errc{} && end == a_text.data() + a_text.size() && std::isfinite(value) ? std::optional{ value } : std::nullopt;
		}

		// 0001ABCD, or Plugin.esp:000ABC with the number the plugin itself has.
		RE::TESForm* FormOf(std::string_view a_text)
		{
			const auto    colon = a_text.rfind(':');
			const auto    digits = colon == std::string_view::npos ? a_text : a_text.substr(colon + 1);
			std::uint32_t id = 0;
			const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), id, 16);
			if (error != std::errc{} || end != digits.data() + digits.size()) {
				return nullptr;
			}
			if (colon == std::string_view::npos) {
				return RE::TESForm::GetFormByID(id);
			}
			const auto data = RE::TESDataHandler::GetSingleton();
			return data ? data->LookupForm(id, a_text.substr(0, colon)) : nullptr;
		}

		std::string Put(std::string_view a_form, float a_ahead)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto here = player ? player->GetParentCell() : nullptr;
			if (!here) {
				return "error: not in the game";
			}
			const auto form = FormOf(a_form);
			const auto shape = form ? RE::fallout_cast<RE::TESModel*>(form) : nullptr;
			const auto file = shape ? shape->GetModel() : nullptr;
			if (!file || !*file) {
				return "error: no such form, or it has no model";
			}
			int        error = 0;
			const auto source = ModelCopy::Load(file, error);
			if (!source) {
				return std::format("error: the model '{}' did not load ({})", file, error);
			}
			std::set<RE::bhkPhysicsSystem*> shared;
			const auto before = ModelCopy::Walk(source.get(), [&](RE::NiAVObject* a_object) {
				if (const auto body = a_object->collisionObject->IsbhkNPCollisionObject()) {
					shared.insert(body->system.get());
				}
			});
			if (before.capped) {
				return std::format("error: more than {} nodes", before.nodes);
			}
			Model made{ .base = form->GetFormID(), .path = file, .copy = ModelCopy::Whole(source.get()) };
			if (!made.copy) {
				return "error: the copy failed";
			}
			bool       foreign = false;
			const auto after = ModelCopy::Walk(made.copy.get(), [&](RE::NiAVObject* a_object) {
				const auto body = a_object->collisionObject->IsbhkNPCollisionObject();
				// Only a body that is the copy's alone: the database's own model is never put in the world, nor moved.
				if (!body || body->sceneObject != a_object || !body->system || shared.contains(body->system.get())) {
					foreign = true;
					return;
				}
				made.bodies.push_back(body);
			});
			if (foreign || made.bodies.empty() || after.collisions != before.collisions) {
				return std::format("error: its collision can't be used: bodies={} of {} ({} in the model) notItsOwn={}", made.bodies.size(), after.collisions, before.collisions, foreign);
			}
			TakeOff(model);
			model = std::move(made);
			place = PlaceOf(*here);
			counts = {};
			lines = 0;
			const auto& at = player->data.location;
			const float heading = player->data.angle.z;
			// The path starts at the model's middle; parked, it has no length.
			Start({ .x = at.x + std::sin(heading) * a_ahead, .y = at.y + std::cos(heading) * a_ahead, .heading = heading }, at.z);
			return std::format("solid: '{}' nodes={} bodies={}: parked {:.0f} ahead once its ground is known", model.path, after.nodes, model.bodies.size(), a_ahead);
		}

		std::string Drive(SolidPath::Kind a_kind, float a_kmh, float a_size)
		{
			if (!model.copy || !ready) {
				return "error: put a model first";
			}
			const SolidPath::Path next{ a_kind, pose.position[0], pose.position[1], pose.angles[2], a_size, a_kmh * SolidPath::UNITS_PER_KMH };
			if (!SolidPath::Valid(next)) {
				return std::format("error: up to {:.0f} km/h, {:.0f} units or more, and {:.0f} at most all the way", SolidPath::MAX_KMH, 4.0f * SolidPath::HALF_BASE, SolidPath::MAX_LENGTH);
			}
			Start(next, pose.position[2]);  // it stays where it is, with whoever stands on it, until the way is known
			return std::format("solid: {} at {:.0f} km/h ({:.0f} units a second), {:.0f} units of way", a_kind == SolidPath::Kind::kLine ? "a line there and back" : "a circle to the right", a_kmh, next.speed, next.Length());
		}

		std::string Describe()
		{
			if (!model.copy) {
				return "solid: none";
			}
			const float top = model.copy->worldBound.center.z + model.copy->worldBound.fRadius;
			return std::format("solid: base={:08X} ready={} hung={} inWorld={} t={:.1f} x={:.0f} y={:.0f} z={:.0f} heading={:.2f} v={:.0f} boundTop={:.0f} radius={:.0f} frames={} added={} lost={} hangs={} onIt={} bumped={} hpFirst={:.1f} hpLow={:.1f} playerFast={:.0f} gapMost={:.1f} watch={} lines={}",
				model.base, ready, model.under != nullptr, InWorld(model), time, pose.position[0], pose.position[1], pose.position[2], pose.angles[2], pose.speed, top, model.copy->worldBound.fRadius,
				counts.frames, counts.added, counts.lost, counts.hangs, counts.onIt, counts.bumped, counts.hpFirst, counts.frames ? counts.hpLow : -1.0f, counts.playerFast, counts.gapMost, watch, lines);
		}
	}

	std::string Command(std::string_view a_args)
	{
		std::vector<std::string_view> args;
		for (const auto part : std::views::split(a_args, ' ')) {
			if (const std::string_view word{ part.begin(), part.end() }; !word.empty()) {
				args.push_back(word);
			}
		}
		if (args.empty()) {
			return Describe();
		}
		if (args[0] == "put" && (args.size() == 2 || args.size() == 3)) {
			const auto ahead = args.size() == 3 ? Number(args[2]) : std::optional{ 600.0f };
			return ahead && std::abs(*ahead) <= 4000.0f ? Put(args[1], *ahead) : "error: up to 4000 ahead";
		}
		if ((args[0] == "line" || args[0] == "circle") && args.size() == 3) {
			const auto kmh = Number(args[1]);
			const auto size = Number(args[2]);
			return kmh && size ? Drive(args[0] == "line" ? SolidPath::Kind::kLine : SolidPath::Kind::kCircle, *kmh, *size) : "error: not a number";
		}
		if (args[0] == "stop" && model.copy && ready) {
			Start({ .x = pose.position[0], .y = pose.position[1], .heading = pose.angles[2] }, pose.position[2]);
			return "solid: parked where it was";
		}
		if (args[0] == "off") {
			Release();
			return "solid: off";
		}
		if (args[0] == "reset" && model.copy) {
			counts = {};
			return "solid: counts from 0";
		}
		if (args[0] == "watch" && args.size() == 2 && (args[1] == "on" || args[1] == "off")) {
			watch = args[1] == "on";
			return Describe();
		}
		return "error: usage: solid [put <form|plugin:form> [ahead] | line <km/h> <length> | circle <km/h> <radius> | stop | off | reset | watch on|off]";
	}

	void Frame()
	{
		if (exiting || (!model.copy && parked.empty())) {
			return;
		}
		mainThread = std::this_thread::get_id();
		const auto now = Clock::now();
		const auto frame = std::min(std::chrono::duration<float>(now - std::exchange(lastFrame, now)).count(), MAX_FRAME);
		if (Hud::LoadingScreenUp()) {
			TakeOff(model);  // the place it stands in may go
			return;
		}
		parked.clear();
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto here = player ? player->GetParentCell() : nullptr;
		if (!model.copy || !here) {
			return;
		}
		if (PlaceOf(*here) != place) {
			TakeOff(model);
			return;
		}
		if (!ready) {
			LookOn(*here);
			if (!ready && !model.world) {
				return;
			}
		} else if (!GameStop::Now()) {
			time += frame;
		}
		if (ready) {
			pose = SolidPath::PoseAt(path, ground, time);
		}
		pose.speed = ready ? pose.speed : 0.0f;
		const auto cell = CellAt(*here, pose.position[0], pose.position[1]);
		const auto under = DynamicNode(cell);
		const auto world = under ? cell->GetbhkWorld() : nullptr;
		if (!under || !world) {
			if (model.under) {
				REX::INFO("SolidModel: its cell is not loaded: taken off");
			}
			TakeOff(model);
			return;
		}
		if (model.world && (model.world.get() != world || !InWorld(model))) {
			++counts.lost;
			REX::WARN("SolidModel: its body was gone from the physics, or the cell has another ({}): put in anew", model.world.get() != world);
			OutOfWorld(model);
		}
		// Over a border between two cells it hangs under the next one's node; its body stays in the physics, which both share.
		if (model.under && (model.under.get() != under || model.copy->parent != under)) {
			Unhang(model);
		}
		Place(*model.copy);
		if (!model.under && (model.copy->parent || !Hang(model, under))) {
			TakeOff(model);
			return;
		}
		RE::NiUpdateData update{};
		model.copy->Update(update);
		if (!model.world) {
			IntoWorld(model, world);
		}
		Note(*player, frame);
	}

	void DropAll()
	{
		if (!exiting && model.copy) {
			REX::INFO("SolidModel: before a load: taken off, on the main thread: {}", std::this_thread::get_id() == mainThread);
			TakeOff(model);  // the copy itself is kept: a load's Release lets it go
		}
	}

	void Release()
	{
		if (exiting) {
			return;
		}
		TakeOff(model);
		parked.push_back(std::exchange(model, {}));
		parked.clear();
		ready = false;
	}

	void AtExit()
	{
		if (!std::exchange(exiting, true)) {
			// Kept on purpose, never deleted, as PlacingPreview's: the engine is going, and a static's destructor would free it after.
			new std::pair{ std::move(model), std::move(parked) };
			model = {};
			parked.clear();
		}
	}
}
