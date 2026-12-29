#include "game/LoadStart.h"

#include "game/HookChain.h"
#include "game/LoadingNotice.h"
#include "game/OpenMenus.h"
#include "game/Rides.h"
#include "net/Session.h"

#include <atomic>

namespace LoadStart
{
	namespace
	{
		// TESForm::formFlags 0x10 on the player's cell: PlayerCharacter_HandlePositionPlayerRequest (+D56330, ID 2232905)
		// drops a queued move to a map marker unmade from such a cell (its second test).
		constexpr std::uint32_t CELL_REFUSES_MARKER = 0x10;

		LoadingNotice::Sender sender;

		// TESObjectDOOR's Activate (vtable slot 64, +469410, ID 2198689) queues our player's move through +D579C0 (ID 2232913)
		// on both its paths, but names the door only on its walk-through one (LoadingNotice.h). Wrapped here: a move it
		// queued is noted, whichever path it took. Activate runs where its caller does (a script's on its own thread), so
		// the note is atomic. The queue's flag is only read there.
		constexpr std::size_t ACTIVATE_INDEX = 0x40;
		using ActivateFn = bool(RE::TESForm*, RE::TESObjectREFR*, RE::TESObjectREFR*, RE::TESBoundObject*, std::int32_t);
		ActivateFn*       originalActivate = nullptr;
		std::atomic<bool> doorQueued{ false };

		bool DoorActivate(RE::TESForm* a_this, RE::TESObjectREFR* a_door, RE::TESObjectREFR* a_by, RE::TESBoundObject* a_object, std::int32_t a_count)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const bool queuedBefore = player && player->queuedTargetLoc.isValid;
			const bool result = originalActivate(a_this, a_door, a_by, a_object, a_count);
			if (player && !queuedBefore && player->queuedTargetLoc.isValid) {
				doorQueued = true;
			}
			return result;
		}

		// A door that fades the screen first (the office's load door on the rig) queues the move later, not in its
		// Activate. Its fade's callback (NormalDoorFadeCallback, +46F380, ID 2198765) and the door's other path (slot 3 of
		// its second vtable, +46B090, ID 2198694) each call the door's teleport (+46AA10, ID 2198691), which queues the
		// move through +D579C0 without naming the door. Both calls are wrapped, so a move they queue is a door's too.
		using TeleportFn = void(void*, std::uint32_t*);
		TeleportFn*           originalTeleport = nullptr;
		constexpr std::size_t FADE_CALLBACK_CALL = 0x1C;  // +46F39C, in +46F380
		constexpr std::size_t DOOR_PATH_CALL = 0x110;     // +46B1A0, in +46B090
		constexpr std::uint8_t CALL_OPCODE = 0xE8;

		void DoorTeleport(void* a_door, std::uint32_t* a_arg)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const bool queuedBefore = player && player->queuedTargetLoc.isValid;
			originalTeleport(a_door, a_arg);
			if (player && !queuedBefore && player->queuedTargetLoc.isValid) {
				doorQueued = true;
			}
		}

		void HookTeleportCalls()
		{
			const auto           teleport = REL::ID(2198691).address();
			const std::uintptr_t sites[] = {
				HookChain::Site(REL::ID(2198765).id(), FADE_CALLBACK_CALL, teleport),
				HookChain::Site(REL::ID(2198694).id(), DOOR_PATH_CALL, teleport),
			};
			for (const auto site : sites) {
				// Hooked only where the call still goes straight to the game's teleport (no other plugin's patch there).
				const bool call = *reinterpret_cast<const std::uint8_t*>(site) == CALL_OPCODE;
				const auto target = call ? site + 5 + *reinterpret_cast<const std::int32_t*>(site + 1) : 0;
				if (target != teleport) {
					REX::WARN("Load start: the door's teleport call at {:X} goes elsewhere (another plugin's patch?); a faded door's move is told as a move", site);
					continue;
				}
				originalTeleport = reinterpret_cast<TeleportFn*>(REL::GetTrampoline().write_call<5>(site, &DoorTeleport));
			}
		}

		// The queued move as the engine's handler reads it (+D56330): PlayerCharacter::queuedTargetLoc (+8E8, a
		// PLAYER_TARGET_LOC), and the two tests it makes first.
		LoadingNotice::Queued Read(const RE::PlayerCharacter& a_player)
		{
			const auto& queued = a_player.queuedTargetLoc;
			LoadingNotice::Queued out;
			out.valid = queued.isValid;
			if (!out.valid) {
				doorQueued = false;  // the move made (or none queued): the next one is noted afresh
				return out;
			}
			out.byDoor = doorQueued.load();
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

	bool Install()
	{
		HookTeleportCalls();
		const auto slot = RE::VTABLE::TESObjectDOOR[0].address() + sizeof(void*) * ACTIVATE_INDEX;
		// The game's door Activate, or another plugin's hook of it (ours goes in front of it and calls it).
		if (!HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), REL::ID(2198689).address()), "Load start: a door's Activate")) {
			REX::WARN("Load start: the door's Activate slot holds something else (another plugin's patch?); a door's move is told as a door only when it names the door");
			return false;
		}
		originalActivate = *reinterpret_cast<ActivateFn**>(slot);
		REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&DoorActivate));
		REX::INFO("Load start: a door's Activate notes the move it queues");
		return true;
	}

	void BeforeMove()
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		const auto queued = Read(*player);
		if (LoadingNotice::MovesNow(queued)) {
			Rides::BeforeTravel();
		}
		if (const auto kind = sender.Frame(queued)) {
			Session::OnLoadStarting(*kind);
		}
	}
}
