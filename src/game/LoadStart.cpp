#include "game/LoadStart.h"

#include "game/LoadingNotice.h"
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
			// The handler's first test: UI::GetMenuOpen's (the menu's kOnStack, +58 bit 6) of "MessageBoxMenu"
			// (+1A87BE0, ID 2284881, through +1A80320, ID 2284747).
			const auto ui = RE::UI::GetSingleton();
			out.messageBox = ui && ui->GetMenuOpen("MessageBoxMenu");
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
