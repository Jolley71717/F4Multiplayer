#include "game/HookChain.h"

#include "Config.h"

// The game's side of HookChain.h, which reads from memory what a call or a vtable slot leads to.
namespace HookChain
{
	namespace
	{
		constexpr std::uint32_t MEM_IMAGE = 0x1000000;
		constexpr std::uint32_t PAGE_GUARD = 0x100;
		constexpr std::uint32_t PAGE_EXECUTE_WRITECOPY = 0x80;
		constexpr std::uint32_t EXECUTABLE = REX::W32::PAGE_EXECUTE | REX::W32::PAGE_EXECUTE_READ | REX::W32::PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
		constexpr std::uint32_t READABLE_CODE = REX::W32::PAGE_EXECUTE_READ | REX::W32::PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

		struct Region
		{
			Module         module = Module::kBad;
			bool           readable = false;  // code that can be read too (a stub's bytes)
			std::uintptr_t end = 0;           // the end of its region
		};

		Region RegionOf(std::uintptr_t a_at)
		{
			REX::W32::MEMORY_BASIC_INFORMATION info{};
			if (a_at == 0 || REX::W32::VirtualQuery(reinterpret_cast<const void*>(a_at), &info, sizeof(info)) != sizeof(info) || info.state != REX::W32::MEM_COMMIT ||
				(info.protect & PAGE_GUARD) != 0 || (info.protect & EXECUTABLE) == 0) {
				return {};
			}
			static const auto game = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
			static const auto self = reinterpret_cast<std::uintptr_t>(REX::W32::GetCurrentModule());
			const auto        base = reinterpret_cast<std::uintptr_t>(info.allocationBase);
			Region            region;
			region.readable = (info.protect & READABLE_CODE) != 0;
			region.end = reinterpret_cast<std::uintptr_t>(info.baseAddress) + info.regionSize;
			region.module = base == game ? Module::kGame : base == self ? Module::kSelf : info.type == MEM_IMAGE ? Module::kOther : Module::kNone;
			return region;
		}

		// a_at's function and its module, through one branch stub when a_at is one (a plugin's trampoline, ours included).
		std::pair<std::uintptr_t, Module> Follow(std::uintptr_t a_at)
		{
			const auto region = RegionOf(a_at);
			if (region.module == Module::kNone && region.readable && region.end - a_at >= STUB_SIZE) {
				std::array<std::uint8_t, STUB_SIZE> bytes{};
				std::memcpy(bytes.data(), reinterpret_cast<const void*>(a_at), bytes.size());
				if (const auto to = StubTarget(bytes)) {
					return { *to, RegionOf(*to).module };
				}
			}
			return { a_at, region.module };
		}

		// The call or jump at a_site, as a_target (CallTarget or JumpTarget) reads it.
		template <class Target>
		Found AtBranch(std::uintptr_t a_site, std::uintptr_t a_expected, Target a_target)
		{
			if (RegionOf(a_site).module != Module::kGame) {
				return {};
			}
			std::array<std::uint8_t, 5> bytes{};
			std::memcpy(bytes.data(), reinterpret_cast<const void*>(a_site), bytes.size());
			const std::optional<std::uintptr_t> target = a_target(bytes, a_site);
			if (!target) {
				return {};
			}
			const auto [function, module] = Follow(*target);
			auto holder = Judge(function, a_expected, module, false);
			// bChainHooks off: a call or jump another plugin hooked first is left to it, as before chaining. Not slots: a
			// plugin's hook on a call may read where it was called from, which ours in front of it would change.
			if (holder == Holder::kPlugin && !Config::Get().chainHooks) {
				holder = Holder::kPluginKept;
			}
			return { holder, *target, function };
		}
	}

	Found AtCall(std::uintptr_t a_site, std::uintptr_t a_expected)
	{
		return AtBranch(a_site, a_expected, [](std::span<const std::uint8_t, 5> a_bytes, std::uintptr_t a_at) { return CallTarget(a_bytes, a_at); });
	}

	Found AtJump(std::uintptr_t a_site, std::uintptr_t a_expected)
	{
		return AtBranch(a_site, a_expected, [](std::span<const std::uint8_t, 5> a_bytes, std::uintptr_t a_at) { return JumpTarget(a_bytes, a_at); });
	}

	Found AtSlot(std::uintptr_t a_value, std::uintptr_t a_expected)
	{
		const auto [function, module] = Follow(a_value);
		return { Judge(function, a_expected, module, true), a_value, function };
	}

	std::string Where(std::uintptr_t a_at)
	{
		REX::W32::MEMORY_BASIC_INFORMATION info{};
		if (a_at != 0 && REX::W32::VirtualQuery(reinterpret_cast<const void*>(a_at), &info, sizeof(info)) == sizeof(info) && info.type == MEM_IMAGE && info.allocationBase) {
			wchar_t path[REX::W32::MAX_PATH]{};
			const auto n = REX::W32::GetModuleFileNameW(reinterpret_cast<REX::W32::HMODULE>(info.allocationBase), path, static_cast<std::uint32_t>(std::size(path)));
			if (n > 0 && n < std::size(path)) {
				std::wstring_view name{ path, n };
				if (const auto slash = name.find_last_of(L"\\/"); slash != std::wstring_view::npos) {
					name.remove_prefix(slash + 1);
				}
				std::string out;
				for (const auto c : name) {
					out += c < 0x80 ? static_cast<char>(c) : '?';
				}
				return std::format("{}+{:X}", out, a_at - reinterpret_cast<std::uintptr_t>(info.allocationBase));
			}
		}
		return std::format("{:X}", a_at);
	}

	bool Note(const Found& a_found, std::string_view a_what)
	{
		if (a_found.holder == Holder::kPlugin) {
			REX::INFO("{} holds another plugin's hook ({}). Ours goes in front of it and calls it, so both run", a_what, Where(a_found.function));
		}
		return a_found.Chains();
	}
}
