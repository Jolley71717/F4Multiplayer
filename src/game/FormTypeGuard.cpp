#include "game/FormTypeGuard.h"

#include "game/FormTypeLookup.h"
#include "game/Hud.h"
#include "game/UiMainMenuEntry.h"

#include <array>
#include <atomic>
#include <charconv>
#include <cstring>
#include <format>
#include <thread>

namespace FormTypeGuard
{
	namespace
	{
		bool installed = false;

		std::uintptr_t Function()
		{
			static_assert(FormTypeLookup::FUNCTION_ID == 2193107);  // the number spelled out for tools/addrcheck.ps1
			return REL::ID(2193107).address();
		}

		// One byte: a thread in the function meanwhile runs either jump, and both are whole.
		void SetJump(std::uint8_t a_opcode)
		{
			REL::WriteSafe(Function() + FormTypeLookup::JUMP_AT, &a_opcode, sizeof(a_opcode));
		}

		struct JumpScope
		{
			explicit JumpScope(bool a_fixed)
			{
				if (!a_fixed) {
					SetJump(FormTypeLookup::JUMP_IF_NEW);
				}
			}
			~JumpScope() { SetJump(FormTypeLookup::JUMP_ALWAYS); }

			JumpScope(const JumpScope&) = delete;
			JumpScope& operator=(const JumpScope&) = delete;
		};

		// Two threads on the game's own function, one asking for INFO and one for CELL, and how many answers were wrong.
		std::string Race(bool a_fixed, std::uint32_t a_millions)
		{
			using lookup_t = std::uint32_t (*)(std::uint32_t);
			const auto          lookup = reinterpret_cast<lookup_t>(Function());
			const std::uint32_t count = a_millions * 1'000'000;
			std::atomic<int>    ready{ 0 };
			const auto          ask = [&](std::uint32_t a_signature, std::uint32_t a_type) {
				ready.fetch_add(1);
				while (ready.load() < 2) {
				}
				std::uint32_t wrong = 0;
				for (std::uint32_t i = 0; i < count; ++i) {
					wrong += lookup(a_signature) != a_type ? 1 : 0;
				}
				return wrong;
			};
			const JumpScope jump{ a_fixed };
			std::uint32_t   cells = 0;
			std::uint32_t   infos = 0;
			{
				std::jthread other{ [&] { cells = ask(FormTypeLookup::CELL, FormTypeLookup::CELL_TYPE); } };
				infos = ask(FormTypeLookup::INFO, FormTypeLookup::INFO_TYPE);
			}
			const auto line = std::format("fix {}: {} wrong of {} million INFO lookups, {} wrong of {} million CELL lookups", a_fixed ? "on" : "off", infos, a_millions, cells, a_millions);
			REX::INFO("Form types: race (dev), {}", line);
			return line;
		}
	}

	void Install()
	{
		std::array<std::uint8_t, FormTypeLookup::START.size()> bytes{};
		std::memcpy(bytes.data(), reinterpret_cast<const void*>(Function()), bytes.size());
		if (!FormTypeLookup::Matches(bytes)) {
			REX::WARN("Form types: the game's lookup (+312530) isn't as 1.11.240 has it (another plugin's patch?); left as it is, so the game's rare crash while an area loads can still happen");
			return;
		}
		SetJump(FormTypeLookup::JUMP_ALWAYS);
		installed = true;
		REX::INFO("Form types: the game's lookup no longer reuses its last answer, which two loading threads could mix up (a rare crash of the game's own while an area loads)");
	}

	std::string Command(std::string_view a_args)
	{
		constexpr std::string_view USAGE = "error: usage: formtype [status | race on|off [millions of lookups, 1 to 20]]";
		if (a_args.empty() || a_args == "status") {
			return installed ? "the fix is on" : "the fix is not in: the game's function isn't as 1.11.240 has it (see the log)";
		}
		const bool off = a_args.starts_with("race off");
		if (!off && !a_args.starts_with("race on")) {
			return std::string{ USAGE };
		}
		auto rest = a_args.substr(off ? 8 : 7);
		auto millions = FormTypeLookup::RACE_MILLIONS;
		if (!rest.empty()) {
			if (rest.front() != ' ') {
				return std::string{ USAGE };
			}
			rest.remove_prefix(1);
			const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), millions);
			if (error != std::errc{} || end != rest.data() + rest.size() || millions == 0 || millions > FormTypeLookup::MAX_RACE_MILLIONS) {
				return std::string{ USAGE };
			}
		}
		if (!installed) {
			return "error: the fix is not in, so there is nothing to turn off and on";
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!FormTypeLookup::MayRace({ UiMainMenuEntry::MainMenuThere(), Hud::LoadingScreenUp(), player && player->GetParentCell() })) {
			return "error: only at the main menu, before any save is loaded and with nothing loading: with the fix off, a form read meanwhile could be spoiled";
		}
		return Race(!off, millions);
	}
}
