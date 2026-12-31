#include "game/CreationsReply.h"

#include "MainThread.h"
#include "game/HookChain.h"
#include "game/UiMainMenuEntry.h"

#include <atomic>

namespace CreationsReply
{
	namespace
	{
		// StartMenuBase's EnterCreationClub (its Call, +B01440, ID 2224526, case 0x2C; MainMenu.swf calls it from
		// StartState(CREATIONCLUB_STATE), which its SetCreationsMode enters on the UI message "SetToCreationsState") hands
		// Bethesda.net's server-status request (+1EB4410, ID 2303723) a std::function of a lambda that keeps `this`, the
		// menu, at +08 (its copy, +B04930, ID 4483066, copies +08 alone). The request's completion (+1ED5570, ID 2304046)
		// calls the function's slot 2, +B04960 (ID 11752899): on a good answer it calls the menu's virtual at +B8 with no
		// check that the menu still lives.
		struct ServerStatusCallback  // std::_Func_impl_no_alloc<lambda_b4c5b0b4...>; F4MPTypes.h: EnterCreationClubCallback_F4MP
		{
			std::uintptr_t     vtable;  // 00
			RE::StartMenuBase* menu;    // 08
		};
		static_assert(offsetof(ServerStatusCallback, menu) == 0x08);
		static_assert(sizeof(ServerStatusCallback) == 0x10);

		// The lambda's std::function vtable (+253FF98) and its _Do_call slot.
		constexpr std::size_t DO_CALL_INDEX = 2;
		constexpr REL::ID     ANSWER{ 11752899 };  // +B04960, what the slot holds in 1.11.240

		// (this, BNetResult&&, std::uint64_t&&, const BSExternalServerStatusInfo&): every argument by address.
		using DoCallFn = void (*)(ServerStatusCallback*, void*, void*, const void*);
		DoCallFn original = nullptr;

		std::atomic<std::uint32_t> dropped{ 0 };

		// The answer came on the main thread in the crash, where the menus are made, updated and destroyed: a menu
		// UiMainMenuEntry still has (the main menu, or the pause menu: the same class, StartMenuBase, the same Call) then
		// lives for the whole callback. Bethesda.net's completion thread isn't otherwise known, so a drop says which it was.
		void DoCallHook(ServerStatusCallback* a_this, void* a_result, void* a_id, const void* a_info)
		{
			// No update seen through our hook (another plugin's that doesn't chain): nothing is known of the menus, and the
			// game's own behaviour is kept rather than every answer dropped.
			if (UiMainMenuEntry::UpdatesSeen() && !UiMainMenuEntry::StillThere(a_this->menu)) {
				// Nothing of the answer is for anyone now: it would show a box or open the Creations or login menu for a menu
				// that is gone (a load already under way).
				const auto count = ++dropped;
				REX::WARN("CreationsReply: Bethesda.net's answer for the Creations menu came after the menu it was asked from had closed; let go ({} so far; on the main thread: {})",
					count, MainThread::IsMain());
				return;
			}
			original(a_this, a_result, a_id, a_info);
		}
	}

	void Install()
	{
		const auto vtable = RE::VTABLE::std___Func_impl_no_alloc__lambda_b4c5b0b43adc9175cc4e5b0308e10dbd__void_BSPlatform__BNetResult_unsigned__int64_BSPlatform__BSExternalServerStatusInfoconst_[0].address();
		const auto slot = vtable + sizeof(void*) * DO_CALL_INDEX;
		const auto current = *reinterpret_cast<std::uintptr_t*>(slot);
		// The game's callback, or another plugin's hook of the slot, which ours then calls for every answer it lets through.
		if (!HookChain::Note(HookChain::AtSlot(current, ANSWER.address()), "CreationsReply: the Creations server check's callback")) {
			REX::WARN("CreationsReply: the Creations server check's callback is {:X}, not 1.11.240's {:X} (another plugin's hook?); left alone", current, ANSWER.address());
			return;
		}
		original = reinterpret_cast<DoCallFn>(current);
		REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&DoCallHook));
		REX::INFO("CreationsReply: the Creations server check's callback runs only for a menu that still exists (vtable {:X})", vtable);
	}
}
