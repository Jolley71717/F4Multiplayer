#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The call guard: calls out of this module into code that is not ours (Windows' network and timer functions, which ENet
// and the standard library's clock call, and Steam's) go through a small thunk (CallGuardThunk.asm) that keeps the
// caller's nonvolatile registers (rbx, rbp, rsi, rdi, r12 to r15, xmm6 to xmm15) aside, makes the call, and checks them
// when it comes back. A register a callee changed and did not put back, which the Windows x64 calling convention never
// allows, is put back, and the call, the registers and the module that hooks that function (if one does) are recorded.
//
// Why (GitHub #836): a player's network thread crashed twice at the same instruction, `while (!stopRequested)` in
// NetClient::Run, with `this` (held in r13 for the whole loop, never written in it) come back as 0 from one of the
// calls the loop makes into Windows. On our rig it never happens; something loaded in that game changes what one of
// those functions leaves in a register. The guard keeps the thread running, says which function did it, and which
// module hooks that function, so the next report names the cause.
//
// The thunk is one set of 128 slots, each a 16-byte stub (CallGuardThunk.asm): a slot is a target, a stub that calls it
// through the thunk, and a name for the log. A slot is taken for each import of this module the guard is put on (its
// import table entry then points at the stub) and for each function pointer Wrap is given (Steam's flat API).
//
// Windows x64 with MSVC's assembler only (F4MP_CALL_GUARD): elsewhere Wrap hands back its target and nothing is guarded.
namespace CallGuard
{
	inline constexpr std::size_t SLOTS = 128;

	// A detection's mask: bits 0 to 7 the general registers below, 8 to 17 xmm6 to xmm15, both found changed after the
	// call (and put back); bits 24 to 31 the thunk's own two copies of a general register disagreeing after the call
	// (the stack under the caller was written over: the copy the thunk restores from may itself be wrong).
	inline constexpr std::array<std::string_view, 8> GENERAL{ "rbx", "rbp", "rsi", "rdi", "r12", "r13", "r14", "r15" };
	inline constexpr std::uint32_t XMM_FIRST_BIT = 8;
	inline constexpr std::uint32_t COPY_FIRST_BIT = 24;

	// "r13", "xmm7, rbx"...: the registers a mask names, comma-separated, general ones first; the thunk's own copies
	// disagreeing are named "the thunk's copy of r13". Pure.
	[[nodiscard]] inline std::string RegisterNames(std::uint32_t a_mask)
	{
		std::string out;
		const auto  add = [&](std::string_view a_name) {
			if (!out.empty()) {
				out += ", ";
			}
			out += a_name;
		};
		for (std::uint32_t bit = 0; bit < GENERAL.size(); ++bit) {
			if (a_mask & (1u << bit)) {
				add(GENERAL[bit]);
			}
		}
		for (std::uint32_t n = 0; n < 10; ++n) {
			if (a_mask & (1u << (XMM_FIRST_BIT + n))) {
				add("xmm" + std::to_string(6 + n));
			}
		}
		for (std::uint32_t bit = 0; bit < GENERAL.size(); ++bit) {
			if (a_mask & (1u << (COPY_FIRST_BIT + bit))) {
				add(std::string{ "the thunk's copy of " } + std::string{ GENERAL[bit] });
			}
		}
		return out;
	}

	// The first instruction of a function, when it is a jump a hook puts there: where it goes. Pure: a_code is the
	// function's first bytes (at least 16 when there are), a_address where they are.
	struct Jump
	{
		enum class Kind
		{
			kNone,      // not one of the jumps below
			kDirect,    // to `target`
			kIndirect,  // to the address stored at `target` (jmp qword ptr [rip+n])
		};
		Kind          kind = Kind::kNone;
		std::uint64_t target = 0;
	};

	[[nodiscard]] inline Jump DecodeJump(std::span<const std::uint8_t> a_code, std::uint64_t a_address)
	{
		const auto at = [&](std::size_t a_i) { return a_i < a_code.size() ? a_code[a_i] : std::uint8_t{ 0 }; };
		const auto i32 = [&](std::size_t a_i) {
			return static_cast<std::int32_t>(static_cast<std::uint32_t>(at(a_i)) | static_cast<std::uint32_t>(at(a_i + 1)) << 8 |
											 static_cast<std::uint32_t>(at(a_i + 2)) << 16 | static_cast<std::uint32_t>(at(a_i + 3)) << 24);
		};
		const auto u64 = [&](std::size_t a_i) {
			std::uint64_t value = 0;
			for (std::size_t b = 0; b < 8; ++b) {
				value |= static_cast<std::uint64_t>(at(a_i + b)) << (8 * b);
			}
			return value;
		};
		if (a_code.size() < 2) {
			return {};
		}
		// jmp rel32; jmp rel8
		if (at(0) == 0xE9 && a_code.size() >= 5) {
			return { Jump::Kind::kDirect, a_address + 5 + static_cast<std::int64_t>(i32(1)) };
		}
		if (at(0) == 0xEB) {
			return { Jump::Kind::kDirect, a_address + 2 + static_cast<std::int64_t>(static_cast<std::int8_t>(at(1))) };
		}
		// jmp qword ptr [rip+n], with or without a REX.W prefix
		if (at(0) == 0xFF && at(1) == 0x25 && a_code.size() >= 6) {
			return { Jump::Kind::kIndirect, a_address + 6 + static_cast<std::int64_t>(i32(2)) };
		}
		if (at(0) == 0x48 && at(1) == 0xFF && at(2) == 0x25 && a_code.size() >= 7) {
			return { Jump::Kind::kIndirect, a_address + 7 + static_cast<std::int64_t>(i32(3)) };
		}
		// mov rax, imm64; jmp rax
		if (at(0) == 0x48 && at(1) == 0xB8 && at(10) == 0xFF && at(11) == 0xE0 && a_code.size() >= 12) {
			return { Jump::Kind::kDirect, u64(2) };
		}
		// mov r11, imm64; jmp r11 (and r10)
		if (at(0) == 0x49 && (at(1) == 0xBB || at(1) == 0xBA) && at(10) == 0x41 && at(11) == 0xFF && at(12) == (at(1) == 0xBB ? 0xE3 : 0xE2) && a_code.size() >= 13) {
			return { Jump::Kind::kDirect, u64(2) };
		}
		// push imm32; mov dword ptr [rsp+4], imm32; ret
		if (at(0) == 0x68 && at(5) == 0xC7 && at(6) == 0x44 && at(7) == 0x24 && at(8) == 0x04 && at(13) == 0xC3 && a_code.size() >= 14) {
			return { Jump::Kind::kDirect, static_cast<std::uint64_t>(static_cast<std::uint32_t>(i32(1))) | static_cast<std::uint64_t>(static_cast<std::uint32_t>(i32(9))) << 32 };
		}
		return {};
	}

	// One call that came back with registers changed, and how often that call did.
	struct Detection
	{
		std::string   name;   // "ws2_32.dll!select"
		std::uint32_t mask;   // the registers (above); the masks of every time, or'd
		std::uint32_t count;  // how many times
	};

	// Where the guard's lines go (the plugin's log; a_warn for a call that came back with registers changed). Unset:
	// nowhere.
	void SetLog(void (*a_log)(bool a_warn, std::string_view a_line));

	// Whether the guard is in (the thunk's stubs found as built, and not turned off). Built only for Windows with MSVC's
	// assembler (F4MP_CALL_GUARD); elsewhere never.
	[[nodiscard]] bool Ready();

	// Turns the guard off before anything is guarded (bCallGuard = false): Wrap and GuardImports then guard nothing.
	void Disable();

	// a_target called through a free slot from now on: the stub to call in its place, or a_target itself when the guard is
	// off or every slot is taken. a_name is what the log calls it ("steam_api64.dll!SteamAPI_RunCallbacks").
	[[nodiscard]] void* Wrap(void* a_target, std::string_view a_name);

	// Every import of a_module (an image's base) from a_dll whose name is in a_names (all of them when a_names is empty,
	// imports by ordinal named from a_dll's exports) called through a slot from now on: its import table entry points
	// at the slot's stub. Returns how many entries now do.
	std::size_t GuardImports(void* a_module, std::string_view a_dll, std::span<const std::string_view> a_names = {});

	// What each slot taken calls ("ws2_32.dll!select"), in the order taken. Any thread.
	[[nodiscard]] std::vector<std::string> Names();

	// The calls that came back with registers changed, in the order first seen. Any thread.
	[[nodiscard]] std::vector<Detection> Detections();

	// The first call that came back with registers changed and was not handed out here before ("ws2_32.dll!select (r13)"),
	// for a notice on screen; empty when there is none. Any thread.
	[[nodiscard]] std::optional<std::string> TakeUnshown();

	// Lines for the log about the guarded imports that go somewhere other than Windows' own code: an import table entry of
	// ours another module put its own function in, or a function whose first instruction jumps into another module (a
	// hook). Only lines that differ from the last time this was asked; empty when nothing is new.
	[[nodiscard]] std::vector<std::string> CheckHooks();

	// For the crash report, written into a_out with no allocation and no lock: "Call guard: ..." lines (what came back
	// with registers changed, and the hooks CheckHooks last found). Returns the length written.
	std::size_t SummaryInto(std::span<char> a_out);
}

extern "C"
{
#ifdef F4MP_CALL_GUARD
	// CallGuardThunk.asm's stubs (16 bytes each) and the slots' targets, which the thunk reads.
	extern const std::uint8_t F4MP_CallGuardStubs[];
	extern void*              F4MP_CallGuardTargets[CallGuard::SLOTS];
#endif

	// Called by the thunk when a call came back with a register changed. a_before and a_after: rbx, rbp, rsi, rdi, r12
	// to r15 before and after the call.
	void F4MP_CallGuardReport(std::uint64_t a_slot, std::uint64_t a_mask, const std::uint64_t* a_before, const std::uint64_t* a_after);
}
