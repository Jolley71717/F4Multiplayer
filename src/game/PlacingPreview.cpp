#include "game/PlacingPreview.h"

#include "MainThread.h"
#include "game/Hud.h"
#include "game/ModelCopy.h"
#include "game/WorkshopCells.h"

#include <set>

namespace PlacingPreview
{
	namespace
	{
		using PlacingRules::Clock;
		using StandInBadge::ModelState;

		// 1.11.240, read statically. A loaded cell's DynamicNode (child 4 of its 3D; null when it has none): what the engine
		// hangs with no reference behind it, its debris and screen effects, and always draws. The 3D's other children have fixed
		// places the engine reads by index, so nothing of ours goes beside them.
		constexpr REL::ID CELL_DYNAMIC_NODE{ 2200580 };
		// What the debris does after it is attached there, or precomputed visibility may hide it, and before it goes: a table
		// keyed by the object's address, with a lock of its own. Always as a pair (Hang, TakeOff).
		constexpr REL::ID KEEP_VISIBLE{ 2317373 };
		constexpr REL::ID KEEP_VISIBLE_END{ 2317374 };
		constexpr REL::ID VISIBILITY_DATA{ 4796381 };  // a global: what both calls take first; null once the engine destroyed it

		// One player's piece here: the copy, with its place, turn and size on it, and the node it hangs from, kept alive by us
		// while it does.
		struct Piece
		{
			std::uint32_t             base = 0;
			RE::NiPointer<RE::NiNode> copy;
			RE::NiPointer<RE::NiNode> under;  // null: hung nowhere
			std::optional<float>      written;  // the fade as we left it a frame ago
			Clock::time_point         toldAt{};
		};

		PlacingRules::Sender           sender;
		PlacingRules::Shown            shown;
		std::map<std::uint32_t, Piece> pieces;   // by player
		std::set<std::uint32_t>        refused;  // objects whose model can't be shown: not asked for again until Release
		// Let go of by DropAll, which may run off the main thread, where nothing of the engine's is freed: the next Frame or
		// Release does it.
		std::vector<Piece>             parked;
		bool                           exiting = false;
		std::uint32_t                  copies = 0;
		std::uint32_t                  hangs = 0;
		std::uint32_t                  logged = 0;
		constexpr std::uint32_t        MAX_LOGS = 60;
		std::uint32_t                  fadesChanged = 0;  // times the engine had changed a fade we wrote the frame before
		std::uint32_t                  fadeLogs = 0;
		constexpr std::uint32_t        MAX_FADE_LOGS = 60;

		void Log(std::string_view a_line)
		{
			if (logged < MAX_LOGS) {
				++logged;
				REX::INFO("PlacingPreview: {}", a_line);
			}
		}

		PlacingRules::Viewer ViewerOf(const RE::PlayerCharacter& a_player, const RE::TESObjectCELL& a_cell)
		{
			const auto&          at = a_player.data.location;
			PlacingRules::Viewer viewer{ .position = { at.x, at.y, at.z } };
			if (a_cell.IsInterior()) {
				viewer.cell = a_cell.GetFormID();
			} else {
				viewer.worldspace = a_cell.worldSpace ? a_cell.worldSpace->GetFormID() : 0;
			}
			return viewer;
		}

		// The node to hang from in the loaded cell that holds the spot: the interior we are in, or the grid's cell there. Null
		// once the cell is detached, though its 3D may stay a while.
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

		// The object's model path: only of one that workshop mode can build (its base is marked by the recipe that makes it), as
		// the number came from another player's game. Null: nothing to show.
		const char* ModelOf(std::uint32_t a_base)
		{
			const auto base = RE::TESForm::GetFormByID<RE::TESBoundObject>(a_base);
			if (!base || (base->inGameFormFlags & 1) == 0) {
				return nullptr;
			}
			const auto model = RE::fallout_cast<RE::TESModel*>(static_cast<RE::TESForm*>(base));
			const auto path = model ? model->GetModel() : nullptr;
			return path && *path ? path : nullptr;
		}

		RE::NiPointer<RE::NiNode> CopyFor(std::uint32_t a_base)
		{
			if (refused.contains(a_base)) {
				return {};
			}
			const auto refuse = [&](std::string_view a_why) {
				refused.insert(a_base);
				Log(std::format("{:08X} is not shown: {}", a_base, a_why));
				return RE::NiPointer<RE::NiNode>{};
			};
			const auto path = ModelOf(a_base);
			if (!path) {
				return refuse("nothing workshop mode builds, or no model");
			}
			int        error = 0;
			const auto source = ModelCopy::Load(path, error);
			if (!source) {
				return refuse(std::format("its model '{}' did not load (error {})", path, error));
			}
			if (ModelCopy::Walk(source.get()).capped) {
				return refuse(StandInBadge::Name(ModelState::kNodeCap));  // a copy could not be walked all through either
			}
			const auto made = ModelCopy::Make(source.get());
			if (!made.copy) {
				return refuse(StandInBadge::Name(made.state));
			}
			++copies;
			Log(std::format("made a copy of '{}' for {:08X} ({} nodes, {} collision object(s) taken off)", path, a_base, made.after.nodes, made.taken));
			return made.copy;
		}

		void KeepVisible(REL::ID a_call, RE::NiNode* a_copy)
		{
			using func_t = void (*)(void*, RE::NiAVObject*);
			static REL::Relocation<void**> data{ VISIBILITY_DATA };
			if (*data) {
				REL::Relocation<func_t>{ a_call }(*data, a_copy);
			}
		}

		// Off the cell's 3D. Frees nothing: the piece still holds the copy, and the node it hung from.
		void TakeOff(Piece& a_piece)
		{
			if (!a_piece.under) {
				return;
			}
			KeepVisible(KEEP_VISIBLE_END, a_piece.copy.get());
			if (a_piece.copy->parent == a_piece.under.get()) {
				a_piece.under->DetachChild(a_piece.copy.get());
			}
		}

		// Its place in the world, straight into its own transform, as the debris under that node has it.
		void Place(Piece& a_piece, const PlacingRules::View& a_view)
		{
			auto&      local = a_piece.copy->local;
			const auto turn = PlacingRules::MatrixOf(a_view.pose.rotation);
			for (std::size_t row = 0; row < 3; ++row) {
				for (std::size_t column = 0; column < 3; ++column) {
					local.rotate.entry[row][column] = turn[row][column];
				}
			}
			local.translate = { a_view.pose.position[0], a_view.pose.position[1], a_view.pose.position[2] };
			local.scale = a_view.scale;
			// Written every frame: whether the engine leaves the fade of a node with no reference alone is not known. What it was
			// found at is logged for the first game that shows one.
			const auto found = a_piece.copy->fadeAmount;
			if (a_piece.written && found != *a_piece.written) {
				++fadesChanged;
			}
			if (const auto now = Clock::now(); a_piece.under && fadeLogs < MAX_FADE_LOGS && now - a_piece.toldAt >= std::chrono::seconds(1)) {
				a_piece.toldAt = now;
				++fadeLogs;
				REX::INFO("PlacingPreview: player {}'s piece: fade found at {:.2f}, written {:.2f}; found changed {} time(s) so far", a_view.playerId, found, a_view.fade, fadesChanged);
			}
			a_piece.copy->fadeAmount = a_view.fade;
			a_piece.written = a_view.fade;
		}

		bool Hang(Piece& a_piece, RE::NiNode* a_under)
		{
			a_under->AttachChild(a_piece.copy.get(), true);
			if (a_piece.copy->parent != a_under) {
				return false;
			}
			KeepVisible(KEEP_VISIBLE, a_piece.copy.get());
			a_piece.under = RE::NiPointer<RE::NiNode>{ a_under };
			++hangs;
			return true;
		}

		void Show(const PlacingRules::View& a_view, RE::NiNode* a_under)
		{
			auto& piece = pieces[a_view.playerId];
			if (piece.base != a_view.base) {
				TakeOff(piece);
				piece = Piece{ .base = a_view.base, .copy = CopyFor(a_view.base) };
			}
			if (!piece.copy) {
				return;
			}
			// Another cell holds the spot now, or the one it hung in was unloaded.
			if (piece.under && (piece.under.get() != a_under || piece.copy->parent != a_under)) {
				TakeOff(piece);
				piece.under.reset();
			}
			if (!a_under) {
				return;
			}
			Place(piece, a_view);  // before it goes on, so the first frame does not draw it at the world's middle
			if (!piece.under) {
				if (piece.copy->parent || !Hang(piece, a_under)) {
					return;
				}
				Log(std::format("player {}'s piece {:08X} is shown at {:.0f} {:.0f} {:.0f}", a_view.playerId, a_view.base, a_view.pose.position[0], a_view.pose.position[1], a_view.pose.position[2]));
			}
			RE::NiUpdateData update{};
			piece.copy->Update(update);
		}
	}

	std::optional<PlacingRules::Word> Say(const std::optional<PlacingRules::Held>& a_held)
	{
		return sender.Frame(a_held, Clock::now());
	}

	void Hear(const Protocol::Placing& a_word)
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
		const auto views = shown.Now(Clock::now());
		if ((views.empty() && pieces.empty() && parked.empty()) || Hud::LoadingScreenUp()) {
			return;
		}
		parked.clear();
		const auto              player = RE::PlayerCharacter::GetSingleton();
		const auto              here = player ? player->GetParentCell() : nullptr;
		std::set<std::uint32_t> seen;
		if (here) {
			const auto viewer = ViewerOf(*player, *here);
			for (const auto& view : views) {
				if (PlacingRules::InSight(view, viewer)) {
					seen.insert(view.playerId);
					Show(view, CellNode(*here, view.pose.position));
				}
			}
		}
		std::erase_if(pieces, [&](auto& a_entry) {
			if (seen.contains(a_entry.first)) {
				return false;
			}
			if (a_entry.second.under) {
				Log(std::format("player {}'s piece {:08X} is shown no more", a_entry.first, a_entry.second.base));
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
		for (auto& [player, piece] : pieces) {
			TakeOff(piece);
			parked.push_back(std::move(piece));  // not freed here: this may be the load's thread
		}
		pieces.clear();
	}

	void Release()
	{
		if (exiting) {
			return;
		}
		DropAll();
		parked.clear();
		refused.clear();
		shown.Clear();
		sender.Forget();
	}

	void AtExit()
	{
		if (std::exchange(exiting, true)) {
			return;
		}
		// Kept on purpose, never deleted: a static's destructor would free them after the renderer is gone.
		if (!pieces.empty() || !parked.empty()) {
			new std::pair{ std::move(pieces), std::move(parked) };
		}
		pieces.clear();
		parked.clear();
	}

	std::string Describe()
	{
		std::string out = std::format("placing: shown={} copies={} hangs={} refused={} parked={} fadesChanged={}", pieces.size(), copies, hangs, refused.size(), parked.size(), fadesChanged);
		for (const auto& [player, piece] : pieces) {
			out += std::format("; player {} base={:08X} copy={} hung={}", player, piece.base, piece.copy != nullptr, piece.under != nullptr);
			if (piece.copy && piece.under) {
				const auto& at = piece.copy->world.translate;
				out += std::format(" at=({:.0f},{:.0f},{:.0f}) scale={:.2f} fade={:.2f} culled={}", at.x, at.y, at.z, piece.copy->world.scale, piece.copy->fadeAmount, piece.copy->GetAppCulled());
			}
		}
		return out;
	}
}
