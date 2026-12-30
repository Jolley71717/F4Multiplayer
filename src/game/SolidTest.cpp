#include "game/SolidTest.h"

#include "MainThread.h"
#include "game/Collisions.h"
#include "game/GameStop.h"
#include "game/Hud.h"
#include "game/ModelCopy.h"
#include "game/OpenMenus.h"
#include "game/PlacingRules.h"
#include "game/SolidPath.h"
#include "game/UiMainMenuEntry.h"
#include "game/WorkshopCells.h"

#include <charconv>
#include <chrono>
#include <numbers>

namespace SolidTest
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		// PlacingPreview's, which has what is known of them.
		constexpr REL::ID CELL_DYNAMIC_NODE{ 2200580 };
		constexpr REL::ID KEEP_VISIBLE{ 2317373 };
		constexpr REL::ID KEEP_VISIBLE_END{ 2317374 };
		constexpr REL::ID VISIBILITY_DATA{ 4796381 };

		constexpr float LONGEST_FRAME = 0.1f;  // seconds: a hitch moves it no further than this
		constexpr float MOST_AHEAD = 20000.0f;
		constexpr float MOST_KMH = 400.0f;
		constexpr float MOST_METRES = 2000.0f;
		constexpr float MOST_TRACE = 600.0f;
		constexpr float DEGREE = std::numbers::pi_v<float> / 180.0f;

		struct Model
		{
			std::uint32_t               base = 0;
			std::string                 path;
			RE::NiPointer<RE::NiNode>   copy;
			RE::NiPointer<RE::NiNode>   under;  // null: hung nowhere
			RE::NiPointer<RE::bhkWorld> world;  // the one its bodies are in, kept alive while they are; null: in none
			bool                        solid = true;  // wanted in the world
			std::uint32_t               cell = 0;      // an interior's, or 0 outside
			std::uint32_t               worldspace = 0;
			SolidPath::Pose             start;
			SolidPath::Drive            drive;
			float                       ran = 0.0f;  // seconds since it set off
			SolidPath::Pose             now;
			float                       turn = 0.0f;  // radians, clockwise: how far the model is turned from the way it goes
			std::uint32_t               adds = 0;
			std::uint32_t               lost = 0;  // times something else had taken its bodies out of the world
		};

		std::optional<Model>             model;
		std::vector<Model>               parked;  // let go of by DropAll: freed by the next Frame or Release
		std::optional<Clock::time_point> last;
		Clock::time_point                traceUntil{};
		Clock::time_point                traceFrom{};
		bool                             exiting = false;

		std::optional<float> Number(std::string_view a_word)
		{
			float value{};
			const auto [end, error] = std::from_chars(a_word.data(), a_word.data() + a_word.size(), value);
			return error == std::errc{} && end == a_word.data() + a_word.size() && std::isfinite(value) ? std::optional{ value } : std::nullopt;
		}

		// "0011F4A2" (load order and all) or "Plugin.esp:F4A2" (the form's own number in that file).
		RE::TESForm* FormOf(std::string_view a_word)
		{
			const auto    colon = a_word.rfind(':');
			const auto    digits = colon == std::string_view::npos ? a_word : a_word.substr(colon + 1);
			std::uint32_t id = 0;
			const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), id, 16);
			if (error != std::errc{} || end != digits.data() + digits.size()) {
				return nullptr;
			}
			if (colon == std::string_view::npos) {
				return RE::TESForm::GetFormByID(id);
			}
			const auto handler = RE::TESDataHandler::GetSingleton();
			return handler ? handler->LookupForm(id, a_word.substr(0, colon)) : nullptr;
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

		// ModelCopy's copy of the database's node (CreateClone and then ProcessClone, both on the source), but with its collision left
		// on: a clone's physics is an instance of its own, and only the shapes, which nothing writes, are the database's.
		RE::NiPointer<RE::NiNode> CopyOf(RE::NiNode* a_source)
		{
			RE::NiCloningProcess cloning{};
			cloning.copyType = RE::NiCloningProcess::CopyType::kCopyExact;
			cloning.appendChar = '$';
			cloning.scale = { 1.0f, 1.0f, 1.0f };
			const auto made = a_source->CreateClone(cloning);
			if (!made) {
				return {};
			}
			const RE::NiPointer<RE::NiObject> held{ made };
			a_source->ProcessClone(cloning);
			const auto node = made->IsNode();
			return node ? RE::NiPointer<RE::NiNode>{ node } : RE::NiPointer<RE::NiNode>{};
		}

		// How many bodies the copy has, and how many of them its world holds.
		std::pair<int, int> Bodies(const Model& a_model)
		{
			int all = 0;
			int added = 0;
			Collisions::ForEach(a_model.copy.get(), [&](RE::bhkNPCollisionObject* a_collision) {
				++all;
				RE::hknpBodyId id{};
				a_collision->GetBodyId(id);
				std::uint32_t raw = 0;
				std::memcpy(&raw, &id, sizeof(raw));
				if (a_model.world && raw != 0x7FFFFFFF && a_model.world->IsBodyAdded(id)) {
					++added;
				}
			});
			return { all, added };
		}

		std::string DescribeBodies(const Model& a_model)
		{
			std::string out;
			Collisions::ForEach(a_model.copy.get(), [&](RE::bhkNPCollisionObject* a_collision) {
				const auto body = a_collision->GetBody();
				if (!body) {
					out += " [no body yet]";
					return;
				}
				const auto&       at = body->m_transform.m_translation;
				const RE::CFilter filter{ body->m_collisionFilterInfo };
				out += std::format(" [body {:X} layer {} group {} flags {:X} at ({:.0f},{:.0f},{:.0f})]", body->m_id.m_value, body->m_collisionFilterInfo & 0x7F, filter.GetSystemGroup(),
					a_collision->flags.flags, at[0] * RE::HK_TO_BS_SCALE, at[1] * RE::HK_TO_BS_SCALE, at[2] * RE::HK_TO_BS_SCALE);
			});
			return out.empty() ? " none" : out;
		}

		// Its bodies into the world the cell has: hung and updated first, so they go in where it stands. Then keyframed, and moved
		// by the engine as the node moves (sync on update).
		void GoSolid(Model& a_model, RE::TESObjectCELL& a_here)
		{
			const auto world = a_here.GetbhkWorld();
			if (!world || a_model.world || !a_model.under) {
				return;
			}
			a_model.world = RE::NiPointer<RE::bhkWorld>{ world };
			++a_model.adds;
			const bool said = world->AddObjects(a_model.copy.get(), true, true, 0, true, nullptr);
			Collisions::ForEach(a_model.copy.get(), [](RE::bhkNPCollisionObject* a_collision) {
				a_collision->SetMotionType(RE::hknpMotionPropertiesId::Preset::kKeyframed);
				a_collision->flags.flags |= static_cast<std::uint16_t>(RE::bhkNPCollisionObjectBase::Flag::kSyncOnUpdate);
			});
			const auto [all, added] = Bodies(a_model);
			REX::INFO("SolidTest: put in the physics world: answered {}, {} of {} bodies in it;{}", said, added, all, DescribeBodies(a_model));
		}

		// Its bodies out of the world, before anything is let go. Frees nothing: the world is still held.
		void GoSoft(Model& a_model)
		{
			if (a_model.world) {
				RE::bhkWorld::RemoveObjects(a_model.copy.get(), true, true);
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
		}

		bool Hang(Model& a_model, RE::NiNode* a_under)
		{
			a_under->AttachChild(a_model.copy.get(), true);
			if (a_model.copy->parent != a_under) {
				return false;
			}
			KeepVisible(KEEP_VISIBLE, a_model.copy.get());
			a_model.under = RE::NiPointer<RE::NiNode>{ a_under };
			return true;
		}

		// Off for good, on the main thread.
		void Remove(std::string_view a_why)
		{
			if (!model) {
				return;
			}
			GoSoft(*model);
			Unhang(*model);
			REX::INFO("SolidTest: gone: {}", a_why);
			model.reset();
			last.reset();
		}

		void Place(Model& a_model)
		{
			const auto turn = PlacingRules::MatrixOf({ 0.0f, 0.0f, a_model.now.heading + a_model.turn });
			auto&      local = a_model.copy->local;
			for (std::size_t row = 0; row < 3; ++row) {
				for (std::size_t column = 0; column < 3; ++column) {
					local.rotate.entry[row][column] = turn[row][column];
				}
			}
			local.translate = { a_model.now.position[0], a_model.now.position[1], a_model.now.position[2] };
			a_model.copy->fadeAmount = 1.0f;
		}

		void Update(Model& a_model)
		{
			RE::NiUpdateData update{};
			a_model.copy->Update(update);
		}

		// Whether our player stands on it: the body under the character controller (Session's SupportOf) is one of its.
		bool StandsOnIt(RE::PlayerCharacter& a_player, const Model& a_model)
		{
			const auto process = a_player.currentProcess;
			const auto controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
			const auto body = controller ? controller->supportBody : nullptr;
			for (auto node = body ? body->GetSceneGraphObject() : nullptr; node; node = node->parent) {
				if (node == a_model.copy.get()) {
					return true;
				}
			}
			return false;
		}

		std::string DescribePlayer(RE::PlayerCharacter& a_player, const Model& a_model)
		{
			RE::NiPoint3 velocity;
			a_player.GetLinearVelocity(velocity);
			const auto  values = RE::ActorValue::GetSingleton();
			const float health = values && values->health ? static_cast<RE::ActorValueOwner&>(a_player).GetActorValue(*values->health) : -1.0f;
			const auto& at = a_player.data.location;
			return std::format("player=({:.1f},{:.1f},{:.1f}) vel=({:.0f},{:.0f},{:.0f}) hp={:.1f} dead={} on={}", at.x, at.y, at.z, velocity.x, velocity.y, velocity.z, health, a_player.IsDead(false),
				StandsOnIt(a_player, a_model));
		}

		void Trace(const Model& a_model, RE::PlayerCharacter& a_player, float a_step)
		{
			std::array<float, 3> body{};
			bool                 found = false;
			Collisions::ForEach(a_model.copy.get(), [&](RE::bhkNPCollisionObject* a_collision) {
				if (const auto havok = a_collision->GetBody()) {
					const auto& at = havok->m_transform.m_translation;
					body = { at[0] * RE::HK_TO_BS_SCALE, at[1] * RE::HK_TO_BS_SCALE, at[2] * RE::HK_TO_BS_SCALE };
					found = true;
				}
				return !found;  // the first alone
			});
			const auto& node = a_model.copy->world.translate;
			REX::INFO("SolidTest: t={:.3f} step={:.4f} node=({:.1f},{:.1f},{:.1f}) heading={:.3f} body={} {}", std::chrono::duration<float>(Clock::now() - traceFrom).count(), a_step, node.x, node.y, node.z,
				a_model.now.heading, found ? std::format("({:.1f},{:.1f},{:.1f})", body[0], body[1], body[2]) : "none", DescribePlayer(a_player, a_model));
		}

		std::string Describe()
		{
			if (!model) {
				return std::format("solidtest: nothing stands (parked={})", parked.size());
			}
			const auto [all, added] = Bodies(*model);
			const auto& at = model->now.position;
			const auto  player = RE::PlayerCharacter::GetSingleton();
			return std::format("solidtest: base={:08X} hung={} solid={} bodies={} inWorld={} adds={} lost={} at=({:.0f},{:.0f},{:.0f}) heading={:.2f} turn={:.0f} kind={} ran={:.1f};{}; {}", model->base,
				model->under != nullptr, model->solid, all, added, model->adds, model->lost, at[0], at[1], at[2], model->now.heading, model->turn / DEGREE, static_cast<int>(model->drive.kind), model->ran, DescribeBodies(*model),
				player ? DescribePlayer(*player, *model) : "no player");
		}

		std::string Show(std::span<const std::string_view> a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto here = player ? player->GetParentCell() : nullptr;
			if (!here || !player->Get3D() || Hud::LoadingScreenUp()) {
				return "error: not in a loaded world";
			}
			const auto ahead = a_args.size() > 1 ? Number(a_args[1]) : 600.0f;
			const auto up = a_args.size() > 2 ? Number(a_args[2]) : 0.0f;
			if (a_args.empty() || a_args.size() > 3 || !ahead || !up || std::abs(*ahead) > MOST_AHEAD || std::abs(*up) > MOST_AHEAD) {
				return "error: usage: solidtest show <baseHex | Plugin.esp:hex> [ahead] [up]";
			}
			const auto form = FormOf(a_args[0]);
			const auto shape = form ? RE::fallout_cast<RE::TESModel*>(form) : nullptr;
			const auto path = shape ? shape->GetModel() : nullptr;
			if (!path || !*path) {
				return "error: no such object, or it has no model";
			}
			const auto began = Clock::now();
			int        error = 0;
			const auto source = ModelCopy::Load(path, error);
			if (!source) {
				return std::format("error: '{}' did not load (error {})", path, error);
			}
			const auto loaded = Clock::now();
			auto       copy = CopyOf(source.get());
			if (!copy) {
				return std::format("error: no copy of '{}'", path);
			}
			const auto copied = Clock::now();
			Remove("another takes its place");
			auto& made = model.emplace();
			made.base = form->GetFormID();
			made.path = path;
			made.copy = std::move(copy);
			if (here->IsInterior()) {
				made.cell = here->GetFormID();
			} else {
				made.worldspace = here->worldSpace ? here->worldSpace->GetFormID() : 0;
			}
			const auto& at = player->data.location;
			const float heading = player->data.angle.z;
			made.start = { { at.x + std::sin(heading) * *ahead, at.y + std::cos(heading) * *ahead, at.z + *up }, heading };
			made.now = made.start;
			const auto ms = [](auto a_from, auto a_to) { return std::chrono::duration<float, std::milli>(a_to - a_from).count(); };
			REX::INFO("SolidTest: '{}' of {:08X}: loaded in {:.1f} ms, copied in {:.1f} ms, {} bodies", path, made.base, ms(began, loaded), ms(loaded, copied), Bodies(made).first);
			return std::format("solidtest: '{}' stands from the next frame at ({:.0f},{:.0f},{:.0f}); {} bodies", path, made.now.position[0], made.now.position[1], made.now.position[2], Bodies(made).first);
		}

		std::string SetOff(SolidPath::Kind a_kind, std::span<const std::string_view> a_args)
		{
			const auto speed = !a_args.empty() ? Number(a_args[0]) : std::nullopt;
			const auto length = a_args.size() > 1 ? Number(a_args[1]) : std::nullopt;
			const auto rise = a_args.size() > 2 ? Number(a_args[2]) : 0.0f;
			if (!speed || !length || !rise || a_args.size() > (a_kind == SolidPath::Kind::kLine ? 3u : 2u) || *speed <= 0.0f || *speed > MOST_KMH || *length <= 0.0f || *length > MOST_METRES ||
				std::abs(*rise) > MOST_AHEAD) {
				return "error: usage: solidtest line <km/h> <metres> [rise] | solidtest circle <km/h> <radius in metres>";
			}
			model->start = model->now;
			model->drive = { a_kind, *speed * SolidPath::UNITS_PER_KMH, *length * SolidPath::UNITS_PER_METRE, *rise };
			model->ran = 0.0f;
			REX::INFO("SolidTest: sets off: kind {} at {:.0f} km/h ({:.0f} units a second), {:.0f} m, rise {:.0f}", static_cast<int>(a_kind), *speed, model->drive.speed, *length, *rise);
			return Describe();
		}
	}

	std::string Command(std::span<const std::string_view> a_args)
	{
		if (a_args.empty()) {
			return Describe();
		}
		const auto what = a_args[0];
		const auto rest = a_args.subspan(1);
		if (what == "show") {
			return Show(rest);
		}
		if (!model) {
			return "error: nothing stands (solidtest show first)";
		}
		if (what == "line") {
			return SetOff(SolidPath::Kind::kLine, rest);
		}
		if (what == "circle") {
			return SetOff(SolidPath::Kind::kCircle, rest);
		}
		if (what == "park" && rest.empty()) {
			model->start = model->now;
			model->drive = {};
			return Describe();
		}
		if (what == "solid" && rest.size() == 1 && (rest[0] == "on" || rest[0] == "off")) {
			model->solid = rest[0] == "on";  // from the next frame
			return Describe();
		}
		if (what == "turn" && rest.size() == 1) {
			if (const auto degrees = Number(rest[0]); degrees && std::abs(*degrees) <= 360.0f) {
				model->turn = *degrees * DEGREE;  // from the next frame
				REX::INFO("SolidTest: turned {:.0f} degrees from the way it goes", *degrees);
				return Describe();
			}
		}
		if (what == "trace" && rest.size() == 1) {
			const auto seconds = Number(rest[0]);
			if (seconds && *seconds >= 0.0f && *seconds <= MOST_TRACE) {
				traceFrom = Clock::now();
				traceUntil = traceFrom + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(*seconds));
				return std::format("solidtest: a line a frame for {:.0f} s", *seconds);
			}
		}
		if (what == "off" && rest.empty()) {
			Remove("asked for");
			return Describe();
		}
		return "error: usage: solidtest [show ... | line ... | circle ... | park | turn <degrees> | solid on|off | trace <seconds> | off]";
	}

	void Frame()
	{
		if (exiting || (!model && parked.empty()) || Hud::LoadingScreenUp()) {
			return;
		}
		parked.clear();
		if (!model) {
			return;
		}
		// Quitting to the main menu, or a death that ends there, is no load, so nothing else takes it off.
		if (OpenMenus::MainMenuOpen() || UiMainMenuEntry::MainMenuThere()) {
			Remove("the main menu is open");
			return;
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto here = player ? player->GetParentCell() : nullptr;
		if (!here) {
			Remove("our player is in no cell");
			return;
		}
		const bool sameSpace = here->IsInterior() ? model->cell == here->GetFormID() : model->cell == 0 && here->worldSpace && here->worldSpace->GetFormID() == model->worldspace;
		if (!sameSpace) {
			Remove("our player went to another space");
			return;
		}
		const auto  time = Clock::now();
		const float gone = last ? std::chrono::duration<float>(time - *last).count() : 0.0f;
		last = time;
		const float step = GameStop::Now() ? 0.0f : (std::min)(gone, LONGEST_FRAME);
		model->ran += step;
		model->now = SolidPath::At(model->start, model->drive, model->ran);

		const auto under = CellNode(*here, model->now.position);
		if (model->under && (model->under.get() != under || model->copy->parent != under)) {
			if (!under) {
				GoSoft(*model);  // its spot was unloaded
				model->world.reset();
			}
			// (Over a border between two loaded cells its bodies stay in the world, which both share, so nobody on it drops.)
			Unhang(*model);
			model->under.reset();
			REX::INFO("SolidTest: {}", under ? "hangs from the next cell now" : "off: its spot is not loaded any more");
		}
		if (!under) {
			return;
		}
		Place(*model);
		if (!model->under && (model->copy->parent || !Hang(*model, under))) {
			return;
		}
		Update(*model);
		if (model->world) {
			const auto [all, added] = Bodies(*model);
			if (model->solid && (added < all || model->world.get() != here->GetbhkWorld())) {
				++model->lost;
				REX::WARN("SolidTest: only {} of {} bodies are still in the world: taken out and put in anew", added, all);
				GoSoft(*model);
				model->world.reset();
			} else if (!model->solid) {
				GoSoft(*model);
				model->world.reset();
				REX::INFO("SolidTest: its bodies are out of the world");
			}
		}
		if (model->solid && !model->world && model->lost < 20) {
			GoSolid(*model, *here);
		}
		if (time < traceUntil) {
			Trace(*model, *player, step);
		}
	}

	void DropAll()
	{
		if (exiting || !model) {
			return;
		}
		GoSoft(*model);
		Unhang(*model);
		REX::INFO("SolidTest: off before a save or a load");
		parked.push_back(std::move(*model));
		model.reset();
		last.reset();
	}

	void Release()
	{
		if (exiting) {
			return;
		}
		DropAll();
		parked.clear();
	}

	void AtExit()
	{
		if (std::exchange(exiting, true)) {
			return;
		}
		// Kept on purpose, never deleted: PlacingPreview's AtExit says why.
		if (model || !parked.empty()) {
			new std::pair{ std::move(model), std::move(parked) };
		}
		model.reset();
		parked.clear();
	}
}
