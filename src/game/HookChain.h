#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// Hooks that keep other plugins' hooks working (docs/HOOKS.md). Every hook the plugin puts on a call or a vtable slot
// first reads what is there. The game's own function, as 1.11.240 has it, is hooked and called on as before. A function
// another plugin put there first (its own hook, in its own DLL, reached straight or through the 14-byte branch stub
// CommonLibF4's and F4SE's trampolines write) is hooked too, and ours calls it in turn, the way CommonLibF4's write_call
// hands back the call's old target. Both plugins' hooks run. Anything else is left alone, with a line in the log. That is
// another function of the game's (not 1.11.240's code there, or another plugin pointed the call elsewhere in the game),
// code that lives in no module (a patch's generated code, which may read the caller's registers and stack, so it can't be
// called from a frame of ours), our own hook (a second install would call itself), or no call at all.
//
// The decisions only, free of the game, so they are unit tested. HookChainGame.cpp reads the game's memory and calls them.
namespace HookChain
{
	// Whose code an address is in (the game reads it with VirtualQuery, and an image's allocation base is its module).
	enum class Module : std::uint8_t
	{
		kGame,  // Fallout4.exe
		kSelf,  // this plugin's DLL
		kOther, // another module, such as a plugin's DLL, F4SE's or a system DLL
		kNone,  // no module, so memory a plugin allocated (a trampoline, generated code)
		kBad,   // not committed, not executable, or unreadable
	};

	enum class Branch : std::uint8_t
	{
		kCall,
		kJump,
	};

	// What holds a hook's place, and what the hook does about it.
	enum class Holder : std::uint8_t
	{
		kGame,       // the function 1.11.240 has there, hooked and chained to
		kPlugin,     // another plugin's function, hooked and chained to (both run)
		kPluginKept, // another plugin's hook on a call, left to it because bChainHooks is off
		kOtherGame,  // another function of the game's, not 1.11.240's code here, left alone
		kGenerated,  // code in no module at a call, which may rely on the caller's frame, left alone
		kOurs,       // our own hook, never chained to itself, left alone
		kNoCall,     // not the `call rel32` (or, asked with AtJump, the `jmp rel32`) looked for, or unreadable, left alone
	};

	// Where a call or slot leads, once judged.
	struct Found
	{
		Holder         holder = Holder::kNoCall;
		std::uintptr_t target = 0;    // what the call or slot holds now (a stub's address, for a stub), which ours calls on
		std::uintptr_t function = 0;  // the function that runs (through a branch stub), which sites are compared by
		[[nodiscard]] constexpr bool Chains() const { return holder == Holder::kGame || holder == Holder::kPlugin; }
	};

	// Where the 5-byte branch at a_at (a_opcode and a rel32) goes, or nothing when it is another instruction.
	constexpr std::optional<std::uintptr_t> BranchTarget(std::uint8_t a_opcode, std::span<const std::uint8_t, 5> a_bytes, std::uintptr_t a_at)
	{
		if (a_bytes[0] != a_opcode) {
			return std::nullopt;
		}
		const std::uint32_t raw = static_cast<std::uint32_t>(a_bytes[1]) | static_cast<std::uint32_t>(a_bytes[2]) << 8 | static_cast<std::uint32_t>(a_bytes[3]) << 16 |
		                          static_cast<std::uint32_t>(a_bytes[4]) << 24;
		return a_at + 5 + static_cast<std::uintptr_t>(static_cast<std::intptr_t>(static_cast<std::int32_t>(raw)));
	}

	// Where the `E8 rel32` at a_at calls, or nothing.
	constexpr std::optional<std::uintptr_t> CallTarget(std::span<const std::uint8_t, 5> a_bytes, std::uintptr_t a_at)
	{
		return BranchTarget(0xE8, a_bytes, a_at);
	}

	// Where the `E9 rel32` at a_at jumps, or nothing. For a function that ends by jumping to another (a tail call): the hook is
	// entered as the other function would be, so it is written as a jump too (write_jmp<5>). A call there would come back to
	// whatever follows the jump, which the game never runs from it.
	constexpr std::optional<std::uintptr_t> JumpTarget(std::span<const std::uint8_t, 5> a_bytes, std::uintptr_t a_at)
	{
		return BranchTarget(0xE9, a_bytes, a_at);
	}

	// The branch stub CommonLibF4's trampoline (REL::Trampoline's JMP14) and F4SE's write for a 5-byte call or jump is
	// `jmp qword ptr [rip+0]` and the 8-byte address it jumps to. Where it goes, or nothing when a_bytes are not one.
	inline constexpr std::size_t STUB_SIZE = 14;
	constexpr std::optional<std::uintptr_t> StubTarget(std::span<const std::uint8_t, STUB_SIZE> a_bytes)
	{
		constexpr std::array<std::uint8_t, 6> JMP_RIP{ 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
		for (std::size_t i = 0; i < JMP_RIP.size(); ++i) {
			if (a_bytes[i] != JMP_RIP[i]) {
				return std::nullopt;
			}
		}
		std::uint64_t to = 0;
		for (std::size_t i = 0; i < 8; ++i) {
			to |= static_cast<std::uint64_t>(a_bytes[6 + i]) << (8 * i);
		}
		return to == 0 ? std::nullopt : std::optional<std::uintptr_t>{ static_cast<std::uintptr_t>(to) };
	}

	// What a call's target or a slot's function is to a hook that expects a_expected there. a_function is the function
	// that runs (followed through a branch stub) and a_module whose code it is in. With a_slot it is a vtable slot (or a
	// function table entry), whose every caller calls it as a whole function, so code in no module is a function too. A
	// call site's target in no module may be a patch's code that reads the caller's registers, so it is left alone.
	constexpr Holder Judge(std::uintptr_t a_function, std::uintptr_t a_expected, Module a_module, bool a_slot)
	{
		if (a_function == 0 || a_module == Module::kBad) {
			return Holder::kNoCall;
		}
		// With a_expected 0 no function is known for the place (a slot read from a live object's class), so any of the game's is.
		if (a_function == a_expected || (a_expected == 0 && a_module == Module::kGame)) {
			return Holder::kGame;
		}
		switch (a_module) {
		case Module::kGame:
			return Holder::kOtherGame;
		case Module::kSelf:
			return Holder::kOurs;
		case Module::kOther:
			return Holder::kPlugin;
		case Module::kNone:
			return a_slot ? Holder::kPlugin : Holder::kGenerated;
		default:
			return Holder::kNoCall;
		}
	}

	// The function that several sites sharing one hook, and so one original, may all chain to. It is the game's a_expected
	// when any site still calls it (the sites that don't are left alone, each keeping the other plugin's patch), else the one
	// plugin function every chainable site reaches. Nothing when no site chains or the plugins' differ.
	constexpr std::optional<std::uintptr_t> Pick(std::span<const Found> a_sites, std::uintptr_t a_expected)
	{
		std::optional<std::uintptr_t> plugin;
		for (const auto& site : a_sites) {
			if (site.holder == Holder::kGame && site.function == a_expected) {
				return a_expected;
			}
			if (site.holder == Holder::kPlugin) {
				if (plugin && *plugin != site.function) {
					return std::nullopt;
				}
				plugin = site.function;
			}
		}
		return plugin;
	}

	// For sites patched all or none, the one function every site reaches (the game's, or one plugin's), or nothing.
	constexpr std::optional<std::uintptr_t> Common(std::span<const Found> a_sites)
	{
		if (a_sites.empty()) {
			return std::nullopt;
		}
		for (const auto& site : a_sites) {
			if (!site.Chains() || site.function != a_sites[0].function) {
				return std::nullopt;
			}
		}
		return a_sites[0].function;
	}

	// Whether a site of a shared hook goes in, given the group's pick. It must reach the same function.
	constexpr bool Joins(const Found& a_site, std::optional<std::uintptr_t> a_pick)
	{
		return a_pick && a_site.Chains() && a_site.function == *a_pick;
	}

	// Where in a function (its code, at a_at) its only branch to a_target is, a call (E8) or a jump (E9), or nothing when it
	// has none or several. For a game version whose code is a little different, where the call a hook goes on has moved: the
	// branch is known by where it leads. With several the right one can't be told, and a hook on the wrong one would do its
	// work at the wrong moment.
	constexpr std::optional<std::size_t> OnlyBranch(std::span<const std::uint8_t> a_code, std::uintptr_t a_at, std::uint8_t a_opcode, std::uintptr_t a_target)
	{
		std::optional<std::size_t> only;
		for (std::size_t i = 0; i + 5 <= a_code.size(); ++i) {
			if (a_code[i] == a_opcode && BranchTarget(a_opcode, a_code.subspan(i).first<5>(), a_at + i) == a_target) {
				if (only) {
					return std::nullopt;
				}
				only = i;
			}
		}
		return only;
	}

	// Whether what is at a site's 1.11.240 offset in another game version is that site. a_inside: the offset is in the piece of
	// the function that its address or its unwind entry covers. The library names addresses inside functions and the game lays
	// some out in pieces with other code between (the workshop menu's, 2224973, whose supply line call is at +2E54 with its
	// first piece ending at +131E), so a place outside is the site too when the branch there leads to the very function.
	constexpr bool AtKnownPlace(const Found& a_found, bool a_inside)
	{
		return a_found.holder == Holder::kGame || (a_inside && (a_found.Chains() || a_found.holder == Holder::kPluginKept));
	}

	constexpr std::string_view Name(Holder a_holder)
	{
		switch (a_holder) {
		case Holder::kGame:
			return "the game's own";
		case Holder::kPlugin:
			return "another plugin's hook";
		case Holder::kPluginKept:
			return "another plugin's hook, left to it (bChainHooks = false)";
		case Holder::kOtherGame:
			return "another function of the game's";
		case Holder::kGenerated:
			return "code in no module (another plugin's patch)";
		case Holder::kOurs:
			return "our own hook";
		case Holder::kNoCall:
		default:
			return "not the call or jump looked for";
		}
	}

	// The game's side (HookChainGame.cpp, in the plugin only).
	//
	// The place of the call (or tail jump) of a_expected in the function with Address Library ID a_function, which every hook
	// on a call asks for here. On 1.11.240 it is a_function + a_offset and nothing is looked at. On an experimental version
	// it is that place if the call is there, else the function's only branch to a_expected, else a place AtCall and AtJump
	// refuse, so the hook steps aside with its own warning. One place is never given to two sites. The answer is kept: asked
	// again after the hook went in, it is the same.
	std::uintptr_t Site(std::uint64_t a_function, std::size_t a_offset, std::uintptr_t a_expected, Branch a_branch = Branch::kCall);
	// What Site found so far on an experimental version, for the log ("212 at the known offset, 3 found by search, ...").
	std::string DescribeSites();
	// What the `call rel32` at a_site leads to, judged against a_expected (the function 1.11.240 calls there).
	Found AtCall(std::uintptr_t a_site, std::uintptr_t a_expected);
	// The same for a tail jump, `jmp rel32`, at a_site. Each refuses the other's instruction.
	Found AtJump(std::uintptr_t a_site, std::uintptr_t a_expected);
	// What a vtable slot (or a function table entry) holding a_value is, judged against a_expected (0 for any of the game's).
	Found AtSlot(std::uintptr_t a_value, std::uintptr_t a_expected);
	// One line in the log when a_what's place holds another plugin's hook (ours goes in front of it and calls it). Returns
	// whether a_found chains. When it doesn't, the caller leaves the place alone with its own warning.
	bool Note(const Found& a_found, std::string_view a_what);
	// Where a_at is, for a log line, as "Module.dll+RVA" or the bare address.
	std::string Where(std::uintptr_t a_at);
}
