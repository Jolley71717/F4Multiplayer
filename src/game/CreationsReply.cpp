#include "game/CreationsReply.h"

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

		// The menu as the UI has it now, if it is the one the callback keeps (held while the game's callback runs); the
		// main menu, or the pause menu (the same class, StartMenuBase, the same Call).
		Scaleform::Ptr<RE::IMenu> Live(const RE::StartMenuBase* a_menu)
		{
			const auto ui = RE::UI::GetSingleton();
			if (!ui || !a_menu) {
				return nullptr;
			}
			const auto kept = static_cast<const RE::IMenu*>(a_menu);
			if (auto menu = ui->GetMenu(RE::MainMenu::MENU_NAME); menu && menu.get() == kept) {
				return menu;
			}
			if (auto menu = ui->GetMenu(RE::PauseMenu::MENU_NAME); menu && menu.get() == kept) {
				return menu;
			}
			return nullptr;
		}

		void DoCallHook(ServerStatusCallback* a_this, void* a_result, void* a_id, const void* a_info)
		{
			const auto menu = Live(a_this->menu);
			if (!menu) {
				// Nothing of the answer is for anyone now: it would show a box or open the Creations or login menu for a menu
				// that is gone (a load already under way).
				const auto count = ++dropped;
				REX::WARN("CreationsReply: Bethesda.net's answer for the Creations menu came after the menu it was asked from had closed; let go ({} so far)", count);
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
		if (current != ANSWER.address()) {
			REX::WARN("CreationsReply: the Creations server check's callback is {:X}, not 1.11.240's {:X} (another plugin's hook?); left alone", current, ANSWER.address());
			return;
		}
		original = reinterpret_cast<DoCallFn>(current);
		REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&DoCallHook));
		REX::INFO("CreationsReply: the Creations server check's callback runs only for a menu still open (vtable {:X})", vtable);
	}
}
