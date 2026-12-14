#include "game/LoadStart.h"

#include "game/LoadingNotice.h"
#include "game/OpenMenus.h"
#include "net/Session.h"

namespace LoadStart
{
	namespace
	{
		// TESForm::formFlags 0x10 on the player's cell: PlayerCharacter_HandlePositionPlayerRequest (+D56330, ID 2232905)
		// drops a queued move to a map marker unmade from such a cell (its second test).
		constexpr std::uint32_t CELL_REFUSES_MARKER = 0x10;

		LoadingNotice::Sender sender;

		// The queued move as the engine's handler reads it (+D56330): PlayerCharacter::queuedTargetLoc (+8E8, a
		// PLAYER_TARGET_LOC), and the two tests it makes first.
		LoadingNotice::Queued Read(const RE::PlayerCharacter& a_player)
		{
			const auto& queued = a_player.queuedTargetLoc;
			LoadingNotice::Queued out;
			out.valid = queued.isValid;
			if (!out.valid) {
				return out;
			}
			// The handler's first test: whether "MessageBoxMenu" is up (+1A87BE0, ID 2284881, through +1A80320, ID 2284747:
			// the menu's kOnStack, +58 bit 6). Asked of OpenMenus, which keeps it from the menu's own open and close events,
			// as the plugin asks every menu (no reference to it taken here).
			out.messageBox = OpenMenus::Open(OpenMenus::Menu::kMessageBox);
			out.door = queued.walkThroughDoor != nullptr;
			out.marker = static_cast<bool>(queued.fastTravelMarker);
			const auto cell = a_player.GetParentCell();
			out.cellRefusesMarker = cell && (cell->GetFormFlags() & CELL_REFUSES_MARKER) != 0;
			return out;
		}
	}

	void BeforeMove()
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		if (const auto kind = sender.Frame(Read(*player))) {
			Session::OnLoadStarting(*kind);
		}
	}
}
