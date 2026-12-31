#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>

// The machine code of an engine-trace probe (docs/ENGINE-TRACE.md), built here as bytes so it can be tested; Trace.cpp
// writes it into memory of its own near the game's code and points the probed place at it.
//
// A stub (but a wrap's, below Build) never wraps the engine's function: it records, puts every register back, and jumps on. The function then runs
// with the arguments, the stack and the return address its caller gave it (the stub is gone from the stack by then), and
// its return goes straight back to that caller with its own value. So one stub serves every signature, float and stack
// arguments included, and nothing of ours is on the stack while the engine's code runs.
//
//   push rax; mov rax, &on; cmp byte [rax], 0; pop rax; je skip     recording off: one load and on to the function
//   pushfq; push rax, rcx, rdx, r8, r9, r10, r11                     every volatile register, and the flags
//   sub rsp, 0x88; movups [rsp+0x20..0x70], xmm0..xmm5               the float arguments (and xmm4, xmm5: vectorcall's)
//   mov r9, r8; mov r8, rdx; mov rdx, rcx; mov ecx, probe            Record(probe, rcx, rdx, r8)
//   mov rax, Record; call rax                                         with rsp 16-aligned and 32 bytes of shadow space
//   movups xmm0..xmm5, [...]; add rsp, 0x88; pop ...; popfq
// skip:
//   <the function's first instructions, moved here>                   entry probes only
//   jmp qword [rip+0]; dq <next>                                      the rest of the function, or the call's or slot's target
//
// At entry rsp is 8 past a 16-byte boundary (the call pushed the return address); pushfq and seven pushes keep it so,
// and 0x88 more puts it on the boundary for the call, as the ABI wants.
namespace Trace::Stub
{
	inline constexpr std::size_t SIZE = 256;  // each stub's room in the trace's memory (a wrap's is about 220 bytes)
	inline constexpr std::size_t JUMP_SIZE = 5;  // the E9/E8 rel32 written at the probed place
	inline constexpr std::size_t MAX_MOVED = 16;

	struct Code
	{
		std::array<std::uint8_t, SIZE> bytes{};
		std::size_t                    size = 0;
		// Where the unwind data's two stretches are (SAVE_UNWIND, WRAP_UNWIND); wrapBegin == wrapEnd: not a wrap.
		std::uint16_t saveBegin = 0, saveEnd = 0, wrapBegin = 0, wrapEnd = 0;

		[[nodiscard]] std::span<const std::uint8_t> View() const { return { bytes.data(), size }; }
	};

	// A rel32 from the end of an instruction at a_next to a_to, when it reaches (2 GB either way).
	constexpr std::optional<std::int32_t> Rel32(std::uintptr_t a_next, std::uintptr_t a_to)
	{
		const auto delta = static_cast<std::int64_t>(a_to) - static_cast<std::int64_t>(a_next);
		if (delta < INT32_MIN || delta > INT32_MAX) {
			return std::nullopt;
		}
		return static_cast<std::int32_t>(delta);
	}

	// A 5-byte jmp (E9) or call (E8) at a_at to a_to.
	constexpr std::optional<std::array<std::uint8_t, JUMP_SIZE>> Branch(std::uint8_t a_opcode, std::uintptr_t a_at, std::uintptr_t a_to)
	{
		const auto rel = Rel32(a_at + JUMP_SIZE, a_to);
		if (!rel) {
			return std::nullopt;
		}
		const auto raw = static_cast<std::uint32_t>(*rel);
		return std::array<std::uint8_t, JUMP_SIZE>{ a_opcode, static_cast<std::uint8_t>(raw), static_cast<std::uint8_t>(raw >> 8), static_cast<std::uint8_t>(raw >> 16),
			static_cast<std::uint8_t>(raw >> 24) };
	}

	constexpr std::optional<std::array<std::uint8_t, JUMP_SIZE>> Jump(std::uintptr_t a_at, std::uintptr_t a_to) { return Branch(0xE9, a_at, a_to); }
	constexpr std::optional<std::array<std::uint8_t, JUMP_SIZE>> CallTo(std::uintptr_t a_at, std::uintptr_t a_to) { return Branch(0xE8, a_at, a_to); }

	// Where a call instruction (E8 rel32) at a_at goes; nothing if a_bytes are not one.
	constexpr std::optional<std::uintptr_t> CallTarget(std::span<const std::uint8_t, JUMP_SIZE> a_bytes, std::uintptr_t a_at)
	{
		if (a_bytes[0] != 0xE8) {
			return std::nullopt;
		}
		const auto raw = static_cast<std::uint32_t>(a_bytes[1]) | (static_cast<std::uint32_t>(a_bytes[2]) << 8) | (static_cast<std::uint32_t>(a_bytes[3]) << 16) |
		                 (static_cast<std::uint32_t>(a_bytes[4]) << 24);
		return static_cast<std::uintptr_t>(static_cast<std::int64_t>(a_at + JUMP_SIZE) + static_cast<std::int32_t>(raw));
	}

	namespace detail
	{
		class Writer
		{
		public:
			constexpr void Put(std::initializer_list<std::uint8_t> a_bytes)
			{
				for (const auto b : a_bytes) {
					Byte(b);
				}
			}

			constexpr void Byte(std::uint8_t a_byte)
			{
				if (code.size < code.bytes.size()) {
					code.bytes[code.size] = a_byte;
				}
				++code.size;  // past the room: Build says so
			}

			constexpr void U32(std::uint32_t a_value)
			{
				for (int i = 0; i < 4; ++i) {
					Byte(static_cast<std::uint8_t>(a_value >> (8 * i)));
				}
			}

			constexpr void U64(std::uint64_t a_value)
			{
				for (int i = 0; i < 8; ++i) {
					Byte(static_cast<std::uint8_t>(a_value >> (8 * i)));
				}
			}

			[[nodiscard]] constexpr std::size_t Size() const { return code.size; }

			constexpr void Patch32(std::size_t a_at, std::uint32_t a_value)
			{
				for (std::size_t i = 0; i < 4; ++i) {
					code.bytes[a_at + i] = static_cast<std::uint8_t>(a_value >> (8 * i));
				}
			}

			Code code;
		};
	}

	// Where the stub is to live, and where its moved instructions came from (an entry probe's function): what a moved
	// instruction that reads rip-relative needs to read the same place from the stub.
	struct Place
	{
		std::uintptr_t stub = 0;
		std::uintptr_t movedFrom = 0;
		std::size_t    ripDisp = 0;  // where in the moved bytes its disp32 is; 0: none
	};

	// The probe number a wrap's stub passes as it returns (Record's a_probe | EXIT): Record writes the row with extra 1.
	inline constexpr std::uint32_t EXIT = 0x80000000;

	// The stub for probe a_probe: a_on is the recording byte's address, a_record the recorder's (void(uint32, uint64,
	// uint64, uint64)), a_moved the function's first whole instructions (none for a call or a slot), a_next where it goes
	// on. With a_wrap the stub calls a_next instead of jumping there, and records again as it returns (see Wrap below).
	// Nothing when it doesn't fit its room, a_moved is too long, or a rip-relative read can't reach its target from the stub.
	//
	// A wrap, after the moved instructions:
	//   sub rsp, 0x48; call qword [next]                 a frame of its own: 0x20 shadow, xmm0 at 0x20, rax at 0x30
	//   mov [rsp+0x30], rax; mov rax, &on; cmp byte [rax], 0; je out
	//   movups [rsp+0x20], xmm0; Record(probe | EXIT, 0, 0, 0); movups xmm0, [rsp+0x20]
	// out:
	//   mov rax, [rsp+0x30]; add rsp, 0x48; ret          the function's value (rax or xmm0) back to its caller
	//   dq next
	// Only for a function that takes no stack arguments, and moved instructions that neither move rsp nor address memory
	// by it (the rest of the function runs in the stub's frame, not the one they saw) (Probes::Wrap).
	constexpr std::optional<Code> Build(std::uint32_t a_probe, std::uintptr_t a_on, std::uintptr_t a_record, std::span<const std::uint8_t> a_moved, std::uintptr_t a_next,
		const Place& a_place = {}, bool a_wrap = false)
	{
		if (a_moved.size() > MAX_MOVED || (a_place.ripDisp != 0 && a_place.ripDisp + 4 > a_moved.size())) {
			return std::nullopt;
		}
		detail::Writer w;
		// Off: rax is saved around the flag's read; cmp sets flags only, which no function takes as an argument.
		w.Put({ 0x50 });              // push rax
		w.Put({ 0x48, 0xB8 });        // mov rax, imm64
		w.U64(a_on);
		w.Put({ 0x80, 0x38, 0x00 });  // cmp byte ptr [rax], 0
		w.Put({ 0x58 });              // pop rax (flags kept)
		w.Put({ 0x0F, 0x84 });        // je rel32 skip
		const auto skipRel = w.Size();
		w.U32(0);
		const auto afterJe = w.Size();
		w.code.saveBegin = static_cast<std::uint16_t>(afterJe);

		w.Put({ 0x9C });                                     // pushfq
		w.Put({ 0x50, 0x51, 0x52 });                         // push rax, rcx, rdx
		w.Put({ 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53 });  // push r8, r9, r10, r11
		w.Put({ 0x48, 0x81, 0xEC, 0x88, 0x00, 0x00, 0x00 });  // sub rsp, 0x88
		for (std::uint8_t x = 0; x < 6; ++x) {                // movups [rsp+0x20+16x], xmmx
			w.Put({ 0x0F, 0x11, static_cast<std::uint8_t>(0x44 | (x << 3)), 0x24, static_cast<std::uint8_t>(0x20 + 0x10 * x) });
		}
		w.Put({ 0x4D, 0x89, 0xC1 });  // mov r9, r8
		w.Put({ 0x49, 0x89, 0xD0 });  // mov r8, rdx
		w.Put({ 0x48, 0x89, 0xCA });  // mov rdx, rcx
		w.Put({ 0xB9 });              // mov ecx, imm32
		w.U32(a_probe);
		w.Put({ 0x48, 0xB8 });  // mov rax, imm64
		w.U64(a_record);
		w.Put({ 0xFF, 0xD0 });                         // call rax
		for (std::uint8_t x = 0; x < 6; ++x) {         // movups xmmx, [rsp+0x20+16x]
			w.Put({ 0x0F, 0x10, static_cast<std::uint8_t>(0x44 | (x << 3)), 0x24, static_cast<std::uint8_t>(0x20 + 0x10 * x) });
		}
		w.code.saveEnd = static_cast<std::uint16_t>(w.Size());  // rsp still where the save left it: the unwind data's range ends here
		w.Put({ 0x48, 0x81, 0xC4, 0x88, 0x00, 0x00, 0x00 });  // add rsp, 0x88
		w.Put({ 0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58 });  // pop r11, r10, r9, r8
		w.Put({ 0x5A, 0x59, 0x58 });                         // pop rdx, rcx, rax
		w.Put({ 0x9D });                                     // popfq

		w.Patch32(skipRel, static_cast<std::uint32_t>(w.Size() - afterJe));
		const auto movedAt = w.Size();
		for (const auto b : a_moved) {
			w.Byte(b);
		}
		if (a_place.ripDisp != 0) {
			// The instruction reads [its own end + disp]: from the stub, the same place is (movedFrom - stub's copy) further.
			const auto& b = a_moved;
			const auto  disp = static_cast<std::int32_t>(static_cast<std::uint32_t>(b[a_place.ripDisp]) | (static_cast<std::uint32_t>(b[a_place.ripDisp + 1]) << 8) |
                                                        (static_cast<std::uint32_t>(b[a_place.ripDisp + 2]) << 16) | (static_cast<std::uint32_t>(b[a_place.ripDisp + 3]) << 24));
			const auto  shift = static_cast<std::int64_t>(a_place.movedFrom) - static_cast<std::int64_t>(a_place.stub + movedAt);
			const auto  moved = static_cast<std::int64_t>(disp) + shift;
			if (moved < INT32_MIN || moved > INT32_MAX) {
				return std::nullopt;
			}
			w.Patch32(movedAt + a_place.ripDisp, static_cast<std::uint32_t>(static_cast<std::int32_t>(moved)));
		}
		if (!a_wrap) {
			w.Put({ 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 });  // jmp qword ptr [rip+0]
			w.U64(a_next);
		} else {
			w.code.wrapBegin = static_cast<std::uint16_t>(w.Size());
			w.Put({ 0x48, 0x83, 0xEC, 0x48 });  // sub rsp, 0x48
			w.Put({ 0xFF, 0x15 });              // call qword ptr [rip+disp32]: next, kept after the ret (no register touched)
			const auto nextRel = w.Size();
			w.U32(0);
			const auto afterCall = w.Size();
			w.Put({ 0x48, 0x89, 0x44, 0x24, 0x30 });  // mov [rsp+0x30], rax
			w.Put({ 0x48, 0xB8 });                    // mov rax, imm64
			w.U64(a_on);
			w.Put({ 0x80, 0x38, 0x00 });  // cmp byte ptr [rax], 0
			w.Put({ 0x0F, 0x84 });        // je rel32 out
			const auto outRel = w.Size();
			w.U32(0);
			const auto afterOut = w.Size();
			w.Put({ 0x0F, 0x11, 0x44, 0x24, 0x20 });  // movups [rsp+0x20], xmm0
			w.Put({ 0xB9 });                          // mov ecx, imm32
			w.U32(a_probe | EXIT);
			w.Put({ 0x31, 0xD2 });        // xor edx, edx
			w.Put({ 0x45, 0x31, 0xC0 });  // xor r8d, r8d
			w.Put({ 0x45, 0x31, 0xC9 });  // xor r9d, r9d
			w.Put({ 0x48, 0xB8 });        // mov rax, imm64
			w.U64(a_record);
			w.Put({ 0xFF, 0xD0 });                    // call rax
			w.Put({ 0x0F, 0x10, 0x44, 0x24, 0x20 });  // movups xmm0, [rsp+0x20]
			w.Patch32(outRel, static_cast<std::uint32_t>(w.Size() - afterOut));
			w.Put({ 0x48, 0x8B, 0x44, 0x24, 0x30 });  // mov rax, [rsp+0x30]
			w.Put({ 0x48, 0x83, 0xC4, 0x48 });        // add rsp, 0x48
			w.Put({ 0xC3 });                          // ret
			w.code.wrapEnd = static_cast<std::uint16_t>(w.Size());
			w.Patch32(nextRel, static_cast<std::uint32_t>(w.Size() - afterCall));
			w.U64(a_next);
		}
		if (w.Size() > SIZE) {
			return std::nullopt;
		}
		return w.code;
	}

	// Where a save's stub left the probed function's own return address, counted in 8 bytes from the recorder's: the recorder's
	// return address itself, then the save's 0x88 bytes, the flags and seven registers.
	inline constexpr std::size_t CALLER_SLOT = 1 + 0x88 / 8 + 8;

	// The return address as an RVA of the image [a_begin, a_end); 0 outside it.
	constexpr std::uint32_t CallerRva(std::uint64_t a_address, std::uintptr_t a_begin, std::uintptr_t a_end)
	{
		return a_address >= a_begin && a_address < a_end ? static_cast<std::uint32_t>(a_address - a_begin) : 0;
	}

	// The x64 unwind data for a stub's two framed stretches (Code's saveBegin..saveEnd, and a wrap's wrapBegin..wrapEnd),
	// so a stack walk taken inside Record (a crash report, a profiler, the exception dispatch) steps over the stub to the
	// engine's caller. Outside them (the off check's push and pop, the restore, the moved instructions) a stub is taken for
	// a leaf: right, but for the few instructions where it has pushed. Each code is UWOP_ALLOC_SMALL (op 2) or, for
	// 0x88, UWOP_ALLOC_LARGE (op 1) with the size / 8 in the next slot; the volatile registers saved need no restoring.
	//   UNWIND_INFO: version 1, no flags; prolog size; count of codes; no frame register; codes, latest first.
	inline constexpr std::array<std::uint8_t, 24> SAVE_UNWIND{
		0x01, 19, 10, 0x00,  // the prolog: pushfq (1), seven pushes (2, 3, 4, 6, 8, 10, 12), sub rsp, 0x88 (19)
		19, 0x01, 0x11, 0x00,  // 19: alloc 0x88 (17 * 8)
		12, 0x02, 10, 0x02, 8, 0x02, 6, 0x02, 4, 0x02, 3, 0x02, 2, 0x02, 1, 0x02,  // each push: alloc 8
	};
	inline constexpr std::array<std::uint8_t, 8> WRAP_UNWIND{
		0x01, 4, 1, 0x00,  // the prolog: sub rsp, 0x48 (4 bytes)
		4, 0x82, 0x00, 0x00,  // 4: alloc 0x48 ((8 + 1) * 8); a slot of padding
	};
}
