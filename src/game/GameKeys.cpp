#include "game/GameKeys.h"

#include "Config.h"
#include "game/UiSettingsRows.h"
#include "net/ModDiff.h"

namespace GameKeys
{
	namespace
	{
		// The game's numbers WhereOf goes by.
		using Context = RE::UserEvents::INPUT_CONTEXT_ID;
		static_assert(WhereOf(std::to_underlying(Context::kMainGameplay)) == Where::kPlay && WhereOf(std::to_underlying(Context::kWorkshop)) == Where::kPlay &&
					  WhereOf(std::to_underlying(Context::kWorkshopAddendum)) == Where::kPlay);
		static_assert(WhereOf(std::to_underlying(Context::kConsole)) == Where::kMenu && WhereOf(std::to_underlying(Context::kPauseMenu)) == Where::kMenu &&
					  WhereOf(std::to_underlying(Context::kCreationClub)) == Where::kMenu);
		static_assert(WhereOf(std::to_underlying(Context::kDebugText)) == Where::kNever && WhereOf(std::to_underlying(Context::kDebugMap)) == Where::kNever);

		// Every control of the keyboard and the mouse, in every input context. The names are the map's own strings: use it at
		// once, before the player can remap anything.
		std::vector<Control> Controls(const RE::ControlMap& a_map)
		{
			std::vector<Control> controls;
			for (std::uint32_t context = 0; context < std::size(a_map.controlMaps); ++context) {
				if (!a_map.controlMaps[context]) {
					continue;
				}
				for (const auto device : { RE::INPUT_DEVICE::kKeyboard, RE::INPUT_DEVICE::kMouse }) {
					for (const auto& mapping : a_map.controlMaps[context]->deviceMappings[std::to_underlying(device)]) {
						controls.push_back({ mapping.eventID.c_str(), context, device == RE::INPUT_DEVICE::kMouse, static_cast<std::uint32_t>(mapping.inputKey) });
					}
				}
			}
			return controls;
		}

		std::string Say(const Control& a_control) { return std::format("{}, input context {:X}", a_control.name, a_control.context); }
	}

	std::string Named(std::uint32_t a_vk, bool a_inMenus)
	{
		const auto map = RE::ControlMap::GetSingleton();
		if (!map) {
			return {};
		}
		const auto controls = Controls(*map);
		const auto control = On(a_vk, controls, a_inMenus);
		return control ? Say(*control) : std::string{};
	}

	std::string Describe()
	{
		const auto map = RE::ControlMap::GetSingleton();
		if (!map) {
			return "error: no control map yet";
		}
		const auto  controls = Controls(*map);
		std::string free;
		std::string out;
		for (std::uint32_t vk = 1; vk < UiKeyNames::NO_KEY; ++vk) {
			const auto name = ModDiff::KeyName(vk);
			std::string on;
			for (const auto& control : controls) {
				if (WhereOf(control.context) == Where::kPlay && SameKey(KeyOf(control.mouse, control.code), vk)) {
					on += std::format("{}{} ({:X})", on.empty() ? "" : ", ", control.name, control.context);
				}
			}
			if (!on.empty()) {
				out += std::format("\n{} = {}", name, on);
			} else if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z') || (vk >= 0x70 && vk <= 0x7B)) {
				free += std::format(" {}", name);
			}
		}
		return std::format("ok: free in play:{}{}", free, out);
	}

	void LogOurs()
	{
		static bool said = false;
		const auto  map = said ? nullptr : RE::ControlMap::GetSingleton();
		if (!map) {
			return;
		}
		said = true;
		const auto  controls = Controls(*map);
		const auto& settings = Config::Get();
		int         shared = 0;
		for (const auto& bind : UiSettingsRows::KEYBINDS) {
			const auto vk = settings.*bind.value;
			if (const auto control = On(vk, controls, UiSettingsRows::ReadInMenus(bind))) {
				++shared;
				REX::INFO("Hotkeys: {} ({}) is the game's key too: {}", bind.key, ModDiff::KeyName(vk), Say(*control));
			}
		}
		if (shared == 0) {
			REX::INFO("Hotkeys: none of our keys is one of the game's ({} controls looked at)", controls.size());
		}
	}
}
