// The engine trace (src/trace, docs/ENGINE-TRACE.md): its probe table, the stubs' machine code (built, then run on this
// machine against functions written here as bytes), the counters, the ring, the filter, the dump's lines and the order
// checks a rig plan asks for.

#include "Test.h"
#include "SourceTree.h"

#include "trace/Mark.h"
#include "trace/Probes.h"
#include "trace/Record.h"
#include "trace/Stub.h"

#include <cctype>
#if defined(_MSC_VER)
#	include <intrin.h>
#endif
#include <tuple>

#if defined(_WIN32) && defined(_M_X64)
#	include <Windows.h>
#	undef ERROR
#endif

namespace
{
	using Trace::Probes::COUNT;
	using Trace::Probes::Kind;
	using Trace::Probes::PROBES;

	std::uint16_t Index(std::string_view a_name)
	{
		const auto i = Trace::Probes::Find(a_name);
		REQUIRE(i < COUNT);
		return static_cast<std::uint16_t>(i);
	}
}

TEST("EngineTrace: every probe has a name of its own, and what it patches is described whole")
{
	std::set<std::string_view>                          names;
	std::set<std::tuple<Kind, std::uint32_t, std::uint32_t>> places;
	std::set<std::uint32_t>                             marks;
	for (const auto& p : PROBES) {
		CHECK(!p.name.empty());
		CHECK(std::ranges::all_of(p.name, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }));
		CHECK(names.insert(p.name).second);
		CHECK(!p.what.empty());
		switch (p.kind) {
		case Kind::kEntry:
			// A rel32 jump's five bytes at least, and whole instructions only: the table names each one in its comment.
			CHECK(p.movedSize >= Trace::Stub::JUMP_SIZE);
			CHECK(p.movedSize <= Trace::Probes::MAX_MOVED);
			CHECK(p.ripDisp == 0 || p.ripDisp + 4 <= p.movedSize);
			CHECK(p.id != 0 && p.rva != 0 && p.at == 0 && p.target == 0);
			break;
		case Kind::kWrap:
			// A thunk's whole instructions, no rip-relative read; no tag (its rows are entered and returned).
			CHECK(p.movedSize >= Trace::Stub::JUMP_SIZE);
			CHECK(p.movedSize <= Trace::Probes::MAX_MOVED);
			CHECK(p.ripDisp == 0);
			CHECK(p.id != 0 && p.rva != 0 && p.at != 0 && p.target == 0);
			CHECK(p.tag.from == Trace::Probes::From::kNone && !p.actor);
			break;
		case Kind::kCall:
			CHECK(p.id != 0 && p.at != 0 && p.target != 0 && p.movedSize == 0);
			break;
		case Kind::kSlot:
			CHECK(p.id != 0 && p.target != 0 && p.movedSize == 0);
			break;
		case Kind::kMark:
			CHECK(p.id == 0 && p.movedSize == 0);
			CHECK(marks.insert(static_cast<std::uint32_t>(p.mark)).second);
			CHECK(Trace::Probes::FindMark(static_cast<std::uint32_t>(p.mark)) < COUNT);
			break;
		}
		if (p.kind != Kind::kMark) {
			CHECK(places.insert({ p.kind, p.id, p.at }).second);
		}
		// Only an actor's tag can be filtered by actor.
		if (p.actor && p.kind != Kind::kMark) {
			CHECK(p.tag.as == Trace::Probes::As::kForm);
		}
	}
	CHECK(Trace::Probes::FindMark(0) == COUNT);
	CHECK(Trace::Probes::Find("no such probe") == COUNT);
}

TEST("EngineTrace: every probe's ID is spelled out in Trace.cpp as a REL::ID with its +RVA, for the address checks")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto source = SourceTree::Read(*root / "src" / "trace" / "Trace.cpp");
	REQUIRE(!source.empty());
	for (const auto& p : PROBES) {
		if (p.kind == Kind::kMark) {
			continue;
		}
		const auto id = std::format("REL::ID{{ {} }},", p.id);
		const auto at = source.find(id);
		if (at == std::string::npos) {
			Test::Fail(__FILE__, __LINE__, std::string{ p.name } + ": " + id + " is not in Trace.cpp");
			continue;
		}
		const auto line = source.substr(at, source.find('\n', at) - at);
		const auto rva = std::format("+{:X}", p.kind == Kind::kCall || p.kind == Kind::kWrap ? p.rva - p.at : p.rva);
		if (line.find(rva) == std::string::npos) {
			Test::Fail(__FILE__, __LINE__, std::string{ p.name } + ": its REL::ID line does not name " + rva);
		}
	}
}

TEST("EngineTrace: a stub records, then goes on to where it was built to, with the moved instructions between")
{
	constexpr std::array<std::uint8_t, 5> moved{ 0x48, 0x89, 0x5C, 0x24, 0x08 };
	constexpr std::uintptr_t              on = 0x1122334455667788, record = 0x0102030405060708, next = 0x7FF612345678;
	const auto                            code = Trace::Stub::Build(7, on, record, moved, next);
	REQUIRE(code);
	REQUIRE(code->size <= Trace::Stub::SIZE);
	const auto bytes = code->View();
	// The flag's address and the recorder's are in it as immediates; the probe's number is the ecx it passes.
	std::uint64_t imm = 0;
	std::memcpy(&imm, bytes.data() + 3, 8);
	CHECK(imm == on);
	CHECK(std::ranges::search(bytes, std::array<std::uint8_t, 5>{ 0xB9, 7, 0, 0, 0 }).size() == 5);
	// The je skips to the moved bytes, which come right before the 14-byte jump on.
	std::int32_t skip = 0;
	std::memcpy(&skip, bytes.data() + 17, 4);
	const auto movedAt = bytes.size() - 14 - moved.size();
	CHECK(21 + static_cast<std::size_t>(skip) == movedAt);
	CHECK(std::ranges::equal(bytes.subspan(movedAt, moved.size()), moved));
	CHECK(std::ranges::equal(bytes.subspan(bytes.size() - 14, 6), std::array<std::uint8_t, 6>{ 0xFF, 0x25, 0, 0, 0, 0 }));
	std::memcpy(&imm, bytes.data() + bytes.size() - 8, 8);
	CHECK(imm == next);

	// Too many moved bytes, or a rip-relative read whose disp32 is past them: no stub.
	std::array<std::uint8_t, 17> tooMany{};
	CHECK(!Trace::Stub::Build(0, on, record, tooMany, next));
	CHECK(!Trace::Stub::Build(0, on, record, moved, next, { .stub = 0x1000, .movedFrom = 0x2000, .ripDisp = 3 }));
}

TEST("EngineTrace: the unwind data describes the stub's save as built, push by push, and a wrap's frame")
{
	constexpr std::array<std::uint8_t, 5> moved{ 0x48, 0x8B, 0xD1, 0x33, 0xC9 };
	const auto                            code = Trace::Stub::Build(7, 0x1000, 0x2000, moved, 0x3000);
	REQUIRE(code);
	const auto bytes = code->View();
	// The save, from saveBegin: pushfq, push rax, rcx, rdx, r8..r11, sub rsp,0x88; the unwind codes end where each does.
	constexpr std::array<std::uint8_t, 19> save{ 0x9C, 0x50, 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53, 0x48, 0x81, 0xEC, 0x88, 0x00, 0x00, 0x00 };
	CHECK(code->saveBegin == 21);
	CHECK(std::ranges::equal(bytes.subspan(code->saveBegin, save.size()), save));
	const auto& u = Trace::Stub::SAVE_UNWIND;
	CHECK(u[0] == 1 && u[1] == save.size() && u[2] == 10 && u[3] == 0);
	constexpr std::array<std::uint8_t, 8> ends{ 12, 10, 8, 6, 4, 3, 2, 1 };  // each push's end, latest first
	CHECK(u[4] == 19 && u[5] == 0x01 && u[6] == 0x88 / 8 && u[7] == 0);
	for (std::size_t i = 0; i < ends.size(); ++i) {
		CHECK(u[8 + 2 * i] == ends[i]);
		CHECK(u[9 + 2 * i] == 0x02);
	}
	// The range ends before rsp moves back: at `add rsp, 0x88`.
	CHECK(std::ranges::equal(bytes.subspan(code->saveEnd, 7), std::array<std::uint8_t, 7>{ 0x48, 0x81, 0xC4, 0x88, 0x00, 0x00, 0x00 }));
	CHECK(code->wrapBegin == code->wrapEnd);

	const auto wrap = Trace::Stub::Build(7, 0x1000, 0x2000, moved, 0x3000, {}, true);
	REQUIRE(wrap);
	REQUIRE(wrap->size <= Trace::Stub::SIZE);
	const auto w = wrap->View();
	CHECK(wrap->wrapEnd > wrap->wrapBegin);
	CHECK(std::ranges::equal(w.subspan(wrap->wrapBegin, 4), std::array<std::uint8_t, 4>{ 0x48, 0x83, 0xEC, 0x48 }));
	CHECK(Trace::Stub::WRAP_UNWIND[1] == 4 && Trace::Stub::WRAP_UNWIND[4] == 4 && Trace::Stub::WRAP_UNWIND[5] == (2 | (((0x48 - 8) / 8) << 4)));
	CHECK(std::ranges::equal(w.subspan(wrap->wrapEnd - 5, 5), std::array<std::uint8_t, 5>{ 0x48, 0x83, 0xC4, 0x48, 0xC3 }));  // add rsp, 0x48; ret
	std::uint64_t next = 0;
	std::memcpy(&next, w.data() + wrap->wrapEnd, 8);
	CHECK(next == 0x3000);
	// The exit call passes the probe with EXIT.
	CHECK(std::ranges::search(w, std::array<std::uint8_t, 5>{ 0xB9, 7, 0, 0, 0x80 }).size() == 5);
}

TEST("EngineTrace: a rip-relative read moved to a stub still reads the same place, or the stub is refused out of its reach")
{
	// mov rax, [rip+0x100] at 0x140001000: reads 0x140001107.
	constexpr std::array<std::uint8_t, 7> moved{ 0x48, 0x8B, 0x05, 0x00, 0x01, 0x00, 0x00 };
	constexpr std::uintptr_t              from = 0x140001000;
	constexpr std::uintptr_t              stub = 0x150000000;
	const auto                            code = Trace::Stub::Build(1, 0, 0, moved, from + 7, { .stub = stub, .movedFrom = from, .ripDisp = 3 });
	REQUIRE(code);
	const auto   movedAt = code->size - 14 - moved.size();
	std::int32_t disp = 0;
	std::memcpy(&disp, code->bytes.data() + movedAt + 3, 4);
	CHECK(stub + movedAt + 7 + static_cast<std::int64_t>(disp) == from + 7 + 0x100);
	// 3 GB away the disp32 can't reach.
	CHECK(!Trace::Stub::Build(1, 0, 0, moved, from + 7, { .stub = from + 0xC0000000ull, .movedFrom = from, .ripDisp = 3 }));
}

TEST("EngineTrace: the 5-byte jump and call reach 2 GB either way, and a call's target is read back")
{
	const auto jump = Trace::Stub::Jump(0x140001000, 0x140002000);
	REQUIRE(jump);
	CHECK((*jump)[0] == 0xE9);
	const auto call = Trace::Stub::CallTo(0x140001000, 0x13F000000);
	REQUIRE(call);
	CHECK((*call)[0] == 0xE8);
	CHECK(Trace::Stub::CallTarget(*call, 0x140001000) == std::optional<std::uintptr_t>{ 0x13F000000 });
	CHECK(!Trace::Stub::CallTarget(*jump, 0x140001000));
	CHECK(!Trace::Stub::Jump(0x140001000, 0x140001000 + 0x80000000ull + 5));
	CHECK(Trace::Stub::Jump(0x140001000, 0x140001000 + 0x7FFFFFFFull + 5));
}

TEST("EngineTrace: a caller is named by its place in the game's image, and 0 outside it")
{
	CHECK(Trace::Stub::CallerRva(0x140513DB5, 0x140000000, 0x144000000) == 0x513DB5);
	CHECK(Trace::Stub::CallerRva(0x140000000, 0x140000000, 0x144000000) == 0);
	CHECK(Trace::Stub::CallerRva(0x13FFFFFFF, 0x140000000, 0x144000000) == 0);
	CHECK(Trace::Stub::CallerRva(0x144000000, 0x140000000, 0x144000000) == 0);
	CHECK(Trace::Stub::CallerRva(0x7FF912345678, 0x140000000, 0x144000000) == 0);
	// Only a stub that saves and jumps on leaves the caller where it is read: a wrap's return has another frame.
	for (const auto& p : PROBES) {
		if (p.tag.from == Trace::Probes::From::kCaller || p.extra.from == Trace::Probes::From::kCaller) {
			CHECK(p.kind == Kind::kEntry);
		}
	}
}

#if defined(_WIN32) && defined(_M_X64)
namespace
{
	struct Seen
	{
		std::uint32_t              probe = 0xFFFFFFFF;
		std::uint64_t              rcx = 0, rdx = 0, r8 = 0;
		std::uint64_t              caller = 0;  // where the probed call returns to (Stub::CALLER_SLOT)
		int                        calls = 0;
		std::vector<std::uint32_t> probes;
		std::uintptr_t             stubFrom = 0, stubTo = 0;  // where the stub is, for the stack walk
		bool                       walked = false;            // the walk went from the stub on to this test's code
	};
	Seen seen;

	// A stack walk from here as the exception dispatch, a debugger or a crash dump's walker takes one (RtlVirtualUnwind,
	// frame by frame, with RtlLookupFunctionEntry, which reads the tables RtlAddFunctionTable added): with the stub's
	// unwind data, the frame after the stub's is its caller's, in this executable. Without it the stub is taken for a
	// leaf and the walk reads a saved register as the return address.
	void Walk()
	{
		CONTEXT context{};
		RtlCaptureContext(&context);
		HMODULE self = nullptr;
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&Walk), &self);
		for (int frame = 0; frame < 16; ++frame) {
			const bool inStub = context.Rip >= seen.stubFrom && context.Rip < seen.stubTo;
			DWORD64    base = 0;
			const auto function = RtlLookupFunctionEntry(context.Rip, &base, nullptr);
			if (!function) {
				if (inStub) {
					return;  // no unwind data: not walked
				}
				context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);  // a leaf
				context.Rsp += 8;
				continue;
			}
			void*   handler = nullptr;
			DWORD64 establisher = 0;
			RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip, function, &context, &handler, &establisher, nullptr);
			if (inStub) {
				HMODULE next = nullptr;
				GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(context.Rip), &next);
				seen.walked = next != nullptr && next == self;
				return;
			}
		}
	}

	// What a stub calls. It uses floats and the volatile registers on purpose: the stub must put back what it touches.
	void TestRecord(std::uint32_t a_probe, std::uint64_t a_rcx, std::uint64_t a_rdx, std::uint64_t a_r8)
	{
		volatile double clobber = std::sqrt(static_cast<double>(a_rcx % 1000) + 2.5) * 3.25;
		volatile float  more = static_cast<float>(clobber) / 7.0f;
		(void)more;
		seen.probe = a_probe;
		seen.rcx = a_rcx;
		seen.rdx = a_rdx;
		seen.r8 = a_r8;
		seen.caller = static_cast<const std::uint64_t*>(_AddressOfReturnAddress())[Trace::Stub::CALLER_SLOT];
		++seen.calls;
		seen.probes.push_back(a_probe);
		if (seen.stubFrom != 0) {
			Walk();
		}
	}

	struct Executable
	{
		std::uint8_t* at = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
		std::array<RUNTIME_FUNCTION, 2> table{};
		bool                            registered = false;

		~Executable()
		{
			if (registered) {
				RtlDeleteFunctionTable(table.data());
			}
			VirtualFree(at, 0, MEM_RELEASE);
		}

		// The stub at a_offset given its unwind data, as Trace.cpp does (the data at 0xF00 and 0xF20 of this memory).
		void Unwind(std::size_t a_offset, const Trace::Stub::Code& a_code)
		{
			Put(0xF00, Trace::Stub::SAVE_UNWIND);
			Put(0xF20, Trace::Stub::WRAP_UNWIND);
			const auto rva = static_cast<DWORD>(a_offset);
			table[0] = { .BeginAddress = rva + a_code.saveBegin, .EndAddress = rva + a_code.saveEnd, .UnwindData = 0xF00 };
			DWORD count = 1;
			if (a_code.wrapEnd > a_code.wrapBegin) {
				table[1] = { .BeginAddress = rva + a_code.wrapBegin, .EndAddress = rva + a_code.wrapEnd, .UnwindData = 0xF20 };
				count = 2;
			}
			registered = RtlAddFunctionTable(table.data(), count, Address(0)) != FALSE;
		}

		void Put(std::size_t a_offset, std::span<const std::uint8_t> a_bytes) { std::memcpy(at + a_offset, a_bytes.data(), a_bytes.size()); }
		std::uintptr_t Address(std::size_t a_offset) const { return reinterpret_cast<std::uintptr_t>(at + a_offset); }
	};
}

TEST("EngineTrace: an entry probe's stub, run: the function gets its five arguments and returns its own value, and the recorder its registers")
{
	Executable mem;
	REQUIRE(mem.at);
	// sum5(a, b, c, d, e) = a + b + c + d + e, beginning mov [rsp+8],rbx (the prologue moved) and keeping rbx.
	constexpr std::array<std::uint8_t, 26> sum5{ 0x48, 0x89, 0x5C, 0x24, 0x08,  // mov [rsp+8], rbx
		0x48, 0x8D, 0x04, 0x11,                                                    // lea rax, [rcx+rdx]
		0x4C, 0x01, 0xC0,                                                          // add rax, r8
		0x4C, 0x01, 0xC8,                                                          // add rax, r9
		0x48, 0x03, 0x44, 0x24, 0x28,                                              // add rax, [rsp+0x28]
		0x48, 0x8B, 0x5C, 0x24, 0x08,                                              // mov rbx, [rsp+8]
		0xC3 };
	mem.Put(0, sum5);
	std::atomic<std::uint8_t> on{ 1 };
	const auto                stubAt = mem.Address(0x1000);
	const auto code = Trace::Stub::Build(42, reinterpret_cast<std::uintptr_t>(&on), reinterpret_cast<std::uintptr_t>(&TestRecord), std::span{ sum5 }.first(5), mem.Address(5),
		{ .stub = stubAt, .movedFrom = mem.Address(0) });
	REQUIRE(code);
	mem.Put(0x1000, code->View());
	mem.Unwind(0x1000, *code);
	REQUIRE(mem.registered);
	const auto jump = Trace::Stub::Jump(mem.Address(0), stubAt);
	REQUIRE(jump);
	mem.Put(0, *jump);
	FlushInstructionCache(GetCurrentProcess(), mem.at, 0x2000);

	using Sum5 = std::int64_t (*)(std::int64_t, std::int64_t, std::int64_t, std::int64_t, std::int64_t);
	const auto fn = reinterpret_cast<Sum5>(mem.at);
	seen = {};
	seen.stubFrom = stubAt;
	seen.stubTo = stubAt + Trace::Stub::SIZE;
	CHECK(fn(1, 20, 300, 4000, 50000) == 54321);
	CHECK(seen.calls == 1);
	CHECK(seen.probe == 42);
	CHECK(seen.rcx == 1);
	CHECK(seen.rdx == 20);
	CHECK(seen.r8 == 300);
	CHECK(seen.walked);  // a stack walk inside the recorder steps over the stub to this test
	// The caller read off the stack is this test's own code, not the stub's nor the probed function's.
	HMODULE self = nullptr;
	HMODULE from = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&Walk), &self);
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(seen.caller), &from);
	CHECK(from != nullptr && from == self);

	// Off: the same answer, and nothing recorded.
	on = 0;
	CHECK(fn(-5, 5, 7, 8, 9) == 24);
	CHECK(seen.calls == 1);
	seen = {};
}

TEST("EngineTrace: a wrap probe's stub, run: the function gets its arguments and returns its value, entered and returned are recorded")
{
	Executable mem;
	REQUIRE(mem.at);
	// four(a, b, c, d) = a + b + c + d, its first two instructions moved (no rsp in them, as a wrap needs).
	constexpr std::array<std::uint8_t, 13> four{ 0x48, 0x89, 0xC8,  // mov rax, rcx
		0x48, 0x01, 0xD0,                                            // add rax, rdx
		0x4C, 0x01, 0xC0,                                            // add rax, r8
		0x4C, 0x01, 0xC8,                                            // add rax, r9
		0xC3 };
	mem.Put(0, four);
	// mad(a, b, c) = (a + b) * c in xmm registers, its first two instructions moved: a float result through the exit.
	constexpr std::array<std::uint8_t, 15> mad{ 0x0F, 0x28, 0xD8,  // movaps xmm3, xmm0
		0xF3, 0x0F, 0x58, 0xD9,                                      // addss xmm3, xmm1
		0xF3, 0x0F, 0x59, 0xDA,                                      // mulss xmm3, xmm2
		0x0F, 0x28, 0xC3,                                            // movaps xmm0, xmm3
		0xC3 };
	mem.Put(0x100, mad);
	std::atomic<std::uint8_t> on{ 1 };
	const auto                stubAt = mem.Address(0x1000);
	const auto code = Trace::Stub::Build(5, reinterpret_cast<std::uintptr_t>(&on), reinterpret_cast<std::uintptr_t>(&TestRecord), std::span{ four }.first(6), mem.Address(6),
		{ .stub = stubAt, .movedFrom = mem.Address(0) }, true);
	REQUIRE(code);
	mem.Put(0x1000, code->View());
	mem.Unwind(0x1000, *code);
	REQUIRE(mem.registered);
	mem.Put(0, *Trace::Stub::Jump(mem.Address(0), stubAt));
	const auto madStub = mem.Address(0x1200);
	const auto madCode = Trace::Stub::Build(6, reinterpret_cast<std::uintptr_t>(&on), reinterpret_cast<std::uintptr_t>(&TestRecord), std::span{ mad }.first(7),
		mem.Address(0x107), { .stub = madStub, .movedFrom = mem.Address(0x100) }, true);
	REQUIRE(madCode);
	mem.Put(0x1200, madCode->View());
	mem.Put(0x100, *Trace::Stub::Jump(mem.Address(0x100), madStub));
	FlushInstructionCache(GetCurrentProcess(), mem.at, 0x2000);

	using Four = std::int64_t (*)(std::int64_t, std::int64_t, std::int64_t, std::int64_t);
	seen = {};
	seen.stubFrom = stubAt;
	seen.stubTo = stubAt + Trace::Stub::SIZE;
	CHECK(reinterpret_cast<Four>(mem.at)(1, 20, 300, 4000) == 4321);
	REQUIRE(seen.probes.size() == 2);
	CHECK(seen.probes[0] == 5);
	CHECK(seen.probes[1] == (5 | Trace::Stub::EXIT));
	CHECK(seen.rcx == 0);  // the exit passes no arguments
	CHECK(seen.walked);    // walked from the exit's call, through the wrap's frame, to this test

	seen = {};
	using Mad = float (*)(float, float, float);
	CHECK(reinterpret_cast<Mad>(mem.at + 0x100)(1.5f, 2.5f, 3.0f) == 12.0f);
	CHECK(seen.probes.size() == 2);

	// Off: the same answers, nothing recorded on the way in or out.
	on = 0;
	seen = {};
	CHECK(reinterpret_cast<Four>(mem.at)(-5, 5, 7, 8) == 15);
	CHECK(reinterpret_cast<Mad>(mem.at + 0x100)(1.0f, 1.0f, 2.0f) == 4.0f);
	CHECK(seen.calls == 0);
}

TEST("EngineTrace: a call or slot probe's stub, run: float arguments and a float result come through")
{
	Executable mem;
	REQUIRE(mem.at);
	// madd(a, b, c) = (a + b) * c, in xmm0..xmm2.
	constexpr std::array<std::uint8_t, 9> madd{ 0xF3, 0x0F, 0x58, 0xC1, 0xF3, 0x0F, 0x59, 0xC2, 0xC3 };
	mem.Put(0, madd);
	std::atomic<std::uint8_t> on{ 1 };
	const auto code = Trace::Stub::Build(3, reinterpret_cast<std::uintptr_t>(&on), reinterpret_cast<std::uintptr_t>(&TestRecord), {}, mem.Address(0));
	REQUIRE(code);
	mem.Put(0x1000, code->View());
	FlushInstructionCache(GetCurrentProcess(), mem.at, 0x2000);
	using Madd = float (*)(float, float, float);
	seen = {};
	seen.stubFrom = mem.Address(0x1000);  // no unwind data given for this one: the walk can't step over it
	seen.stubTo = mem.Address(0x1000 + Trace::Stub::SIZE);
	CHECK(reinterpret_cast<Madd>(mem.at + 0x1000)(1.5f, 2.5f, 3.0f) == 12.0f);
	CHECK(seen.calls == 1);
	CHECK(seen.probe == 3);
	CHECK(!seen.walked);
	seen = {};
}

TEST("EngineTrace: a moved rip-relative read, run from the stub, reads what the function would have")
{
	Executable mem;
	REQUIRE(mem.at);
	// get() = *(uint64*)(its own address + 0x800), by mov rax, [rip+disp32]; ret.
	constexpr std::uint64_t value = 0x0BADC0DE12345678;
	mem.Put(0x807, std::span{ reinterpret_cast<const std::uint8_t*>(&value), sizeof(value) });
	constexpr std::array<std::uint8_t, 8> get{ 0x48, 0x8B, 0x05, 0x00, 0x08, 0x00, 0x00, 0xC3 };  // disp 0x800 from its end (7)
	mem.Put(0, get);
	std::atomic<std::uint8_t> on{ 1 };
	const auto                stubAt = mem.Address(0x2000);
	const auto code = Trace::Stub::Build(9, reinterpret_cast<std::uintptr_t>(&on), reinterpret_cast<std::uintptr_t>(&TestRecord), std::span{ get }.first(7), mem.Address(7),
		{ .stub = stubAt, .movedFrom = mem.Address(0), .ripDisp = 3 });
	REQUIRE(code);
	mem.Put(0x2000, code->View());
	mem.Put(0, *Trace::Stub::Jump(mem.Address(0), stubAt));
	FlushInstructionCache(GetCurrentProcess(), mem.at, 0x3000);
	seen = {};
	CHECK(reinterpret_cast<std::uint64_t (*)()>(mem.at)() == value);
	CHECK(seen.calls == 1);
	CHECK(seen.probe == 9);
}
#endif

TEST("EngineTrace: the recorder counts a selected probe's calls by thread kind, frames and threads, and nothing while off")
{
	Trace::Recorder r;
	r.MakeRing(256);
	const auto reset = Index("Actor_Reset3D");
	r.Record(reset, 10, 100, true, 0x14, 0);
	CHECK(r.Read(reset).calls == 0);  // off
	r.on = 1;
	r.Record(reset, 10, 100, true, 0x14, 0);
	CHECK(r.Read(reset).calls == 0);  // not selected
	r.Select(reset, true);
	r.Record(reset, 10, 100, true, 0x14, 0);
	r.Record(reset, 11, 200, false, 0xFF000801, 1);
	r.Record(reset, 12, 200, false, 0x14, 0);
	const auto s = r.Read(reset);
	CHECK(s.calls == 3);
	CHECK(s.main == 1);
	CHECK(s.other == 2);
	CHECK(s.first == 10);
	CHECK(s.last == 12);
	CHECK(s.threads == 2);
	CHECK(!s.moreThreads);
	for (std::uint32_t t = 1; t <= 10; ++t) {
		r.Record(reset, 13, 1000 + t, false, 0x14, 0);
	}
	CHECK(r.Read(reset).threads == Trace::THREAD_SLOTS);
	CHECK(r.Read(reset).moreThreads);
	// An ordered probe's calls are rows; Clear empties both.
	CHECK(r.Rows().size() == 13);
	r.Clear();
	CHECK(r.Read(reset).calls == 0);
	CHECK(r.Read(reset).first == Trace::NO_FRAME);
	CHECK(r.Rows().empty());
	// A probe not ordered is counted, not a row, until `ring` names it.
	const auto wait = Index("JobList_Wait");
	r.Select(wait, true);
	r.Record(wait, 1, 1, true, 0, 0);
	CHECK(r.Read(wait).calls == 1);
	CHECK(r.Rows().empty());
	r.Order(wait, true);
	r.Record(wait, 1, 1, true, 0, 0);
	CHECK(r.Rows().size() == 1);
}

TEST("EngineTrace: the filter keeps one actor's calls, or the players', and leaves probes that name no actor and our own marks alone")
{
	Trace::Recorder r;
	r.on = 1;
	const auto reset = Index("Actor_Reset3D");
	const auto stage = Index("TESQuest_SetStage");
	const auto disable = Trace::Probes::FindMark(static_cast<std::uint32_t>(Trace::MarkId::kDisable));
	const auto queued = Trace::Probes::FindMark(static_cast<std::uint32_t>(Trace::MarkId::kReset3DQueued));
	r.Select(reset, true);
	r.Select(stage, true);
	r.Select(disable, true);
	r.Select(queued, true);
	r.filter.Only(0xFF000801);
	r.Record(reset, 1, 1, true, 0xFF000801, 0);
	r.Record(reset, 1, 1, true, 0x00012345, 0);
	r.Record(stage, 1, 1, true, 0x0001BBBB, 10);  // a quest: never filtered
	CHECK(r.Read(reset).calls == 1);
	CHECK(r.Read(reset).filtered == 1);
	CHECK(r.Read(stage).calls == 1);
	CHECK(r.filter.Describe() == "FF000801");

	r.filter.Players();
	const std::array<std::uint32_t, 2> players{ 0x14, 0xFF000900 };
	r.filter.SetPlayers(players);
	CHECK(r.filter.Passes(0x14));
	CHECK(r.filter.Passes(0xFF000900));
	CHECK(!r.filter.Passes(0xFF000801));
	CHECK(!r.filter.Passes(0));
	CHECK(r.filter.Describe() == "players");
	// Our marks for an encounter copy, or a stand-in already off the list, are kept: they are what `between` looks for.
	r.Record(disable, 2, 1, true, 0xFF000801, 0);
	r.Record(queued, 2, 1, true, 0xFF000A00, 0);
	CHECK(r.Read(disable).calls == 1);
	CHECK(r.Read(disable).filtered == 0);
	CHECK(r.Read(queued).calls == 1);
	r.filter.All();
	CHECK(r.filter.Passes(0xFF000801));
	CHECK(r.filter.Describe() == "all");
}

TEST("EngineTrace: the ring keeps the newest rows in order and says how many it wrote over")
{
	Trace::Ring ring(8);
	for (std::uint32_t i = 0; i < 20; ++i) {
		ring.Push(static_cast<std::uint16_t>(i % 3), i, 7, i % 2 == 0, i * 10, i);
	}
	std::uint64_t skipped = 99;
	const auto    rows = ring.Read(&skipped);
	REQUIRE(rows.size() == 8);
	CHECK(skipped == 0);
	CHECK(ring.Dropped() == 12);
	CHECK(ring.Lost() == 0);
	CHECK(ring.Written() == 20);
	for (std::size_t k = 0; k < rows.size(); ++k) {
		CHECK(rows[k].seq == 12 + k);
		CHECK(rows[k].frame == 12 + k);
		CHECK(rows[k].tag == (12 + k) * 10);
		CHECK(rows[k].main == ((12 + k) % 2 == 0));
		CHECK(rows[k].probe == (12 + k) % 3);
	}
	// Cleared: empty, nothing dropped, and the next rows numbered from 0 again.
	ring.Clear();
	CHECK(ring.Read().empty());
	CHECK(ring.Dropped() == 0);
	ring.Push(1, 50, 7, true, 1, 2);
	const auto again = ring.Read(&skipped);
	REQUIRE(again.size() == 1);
	CHECK(again[0].seq == 0);
	CHECK(again[0].frame == 50);
	CHECK(skipped == 0);
}

TEST("EngineTrace: threads recording at once lose no count and leave only whole rows, or say they lost some")
{
	Trace::Recorder r;
	r.MakeRing(1 << 12);
	r.on = 1;
	const auto reset = Index("Actor_Reset3D");
	r.Select(reset, true);
	constexpr int THREADS = 4, CALLS = 20000;
	std::vector<std::thread> threads;
	for (int t = 0; t < THREADS; ++t) {
		threads.emplace_back([&r, reset, t] {
			for (int i = 0; i < CALLS; ++i) {
				r.Record(reset, static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(t + 1), t == 0, static_cast<std::uint32_t>(t + 1), static_cast<std::uint32_t>(i));
			}
		});
	}
	for (auto& t : threads) {
		t.join();
	}
	const auto s = r.Read(reset);
	CHECK(s.calls == THREADS * CALLS);
	CHECK(s.main == CALLS);
	CHECK(s.threads == THREADS);
	const auto taken = r.Take();
	CHECK(taken.evidence.dropped == THREADS * CALLS - (1 << 12));
	// Every row the ring holds is one call's: a writer that found its slot taken gave its row up and counted it.
	CHECK(taken.rows.size() + taken.evidence.lost >= (1 << 12));
	for (const auto& row : taken.rows) {
		CHECK(row.thread == row.tag);
		CHECK(row.frame == row.extra);
	}
	CHECK(!taken.evidence.Whole());
}

TEST("EngineTrace: after a clear the ring holds only the rows written since, numbered from 0")
{
	Trace::Ring ring(4);
	ring.Push(1, 1, 1, true, 1, 1);
	ring.Push(1, 2, 1, true, 2, 2);
	ring.Clear();
	ring.Push(2, 10, 1, true, 10, 10);
	const auto rows = ring.Read();
	REQUIRE(rows.size() == 1);
	CHECK(rows[0].probe == 2);
	CHECK(ring.Lost() == 0);
}

TEST("EngineTrace: order says in how many frames a's first call came before b's, and passes only with rows to judge and none missing")
{
	const auto a = Index("Actor_Reset3D");
	const auto b = Index("AIProcess_Update3dModel");
	const auto other = Index("TESQuest_SetStage");
	std::vector<Trace::Row> rows;
	std::uint64_t           seq = 0;
	const auto              add = [&](std::uint16_t a_probe, std::uint32_t a_frame, std::uint32_t a_tag) { rows.push_back({ .seq = seq++, .frame = a_frame, .tag = a_tag, .probe = a_probe }); };
	add(a, 1, 0x10);
	add(other, 1, 0);
	add(b, 1, 0x10);  // frame 1: a, b
	add(b, 2, 0x20);
	add(a, 2, 0x10);  // frame 2: b first
	add(a, 3, 0x10);  // frame 3: a only
	add(b, 4, 0x10);  // frame 4: b only
	add(a, 5, 0x10);
	add(b, 5, 0x20);  // frame 5: a then b, other actors
	const auto byFrame = Trace::Order(rows, a, b, false);
	CHECK(byFrame.groups == 3);
	CHECK(byFrame.held == 2);
	CHECK(byFrame.broke == 1);
	CHECK(byFrame.firstBroke == std::optional<std::uint32_t>{ 2 });
	CHECK(byFrame.onlyA == 1);
	CHECK(byFrame.onlyB == 1);
	const auto byActor = Trace::Order(rows, a, b, true);
	CHECK(byActor.groups == 1);  // only frame 1 has both for one actor
	CHECK(byActor.held == 1);
	CHECK(byActor.broke == 0);
	const Trace::Evidence whole{};
	CHECK(Trace::Describe(byFrame, "A", "B", false, whole) == "order A<B groups=3 held=2 broke=1 onlyA=1 onlyB=1 firstBroke=2 dropped=0 lost=0 verdict=fail");
	CHECK(Trace::Describe(byActor, "A", "B", true, whole) == "order A<B same groups=1 held=1 broke=0 onlyA=3 onlyB=3 firstBroke=none dropped=0 lost=0 verdict=pass");
	// No rows to judge is not a pass, and neither is a ring that dropped or lost rows.
	CHECK(Trace::Describe(Trace::Order({}, a, b, false), "A", "B", false, whole).ends_with("groups=0 held=0 broke=0 onlyA=0 onlyB=0 firstBroke=none dropped=0 lost=0 verdict=empty"));
	CHECK(Trace::Describe(byActor, "A", "B", true, { .dropped = 5 }).ends_with("dropped=5 lost=0 verdict=unproven"));
	CHECK(Trace::Describe(byFrame, "A", "B", false, { .lost = 1 }).ends_with("dropped=0 lost=1 verdict=unproven"));
}

TEST("EngineTrace: order with same matches a give and an equip by their item too, so other items' equips in the frame are no break (rig plan 984)")
{
	using Trace::Probes::NamesForm;
	using Trace::Probes::PROBES;
	const auto give = Index("TESObjectREFR_AddInventoryItem");
	const auto equip = Index("ActorEquipManager_EquipObject");
	REQUIRE(NamesForm(PROBES[give].extra));
	REQUIRE(NamesForm(PROBES[equip].extra));
	CHECK(PROBES[equip].extra.as == Trace::Probes::As::kFormAt);  // through the BGSObjectInstance r8 points to
	CHECK(!NamesForm(PROBES[Index("Actor_Reset3D")].extra));    // a flag: those pairs group by frame and actor alone
	constexpr std::uint32_t STAND_IN = 0xFF0010A6, GRENADE = 0x000EEBED, SUIT = 0x0001EED7, GUN = 0x0000DF42;
	std::vector<Trace::Row> rows;
	std::uint64_t           seq = 0;
	const auto add = [&](std::uint16_t a_probe, std::uint32_t a_frame, std::uint32_t a_item) { rows.push_back({ .seq = seq++, .frame = a_frame, .tag = STAND_IN, .extra = a_item, .probe = a_probe }); };
	// The rig's frame 18660: a redress's console lines equip two other items, then the grenade is given and equipped.
	add(equip, 18660, GUN);
	add(equip, 18660, SUIT);
	add(give, 18660, GRENADE);
	add(equip, 18660, GRENADE);
	// A frame where the grenade's equip came before its give: still a break.
	add(equip, 18700, GRENADE);
	add(give, 18700, GRENADE);
	const auto byItem = Trace::Order(rows, give, equip, true);
	CHECK(byItem.groups == 2);
	CHECK(byItem.held == 1);
	CHECK(byItem.broke == 1);
	CHECK(byItem.firstBroke == std::optional<std::uint32_t>{ 18700 });
	CHECK(byItem.onlyB == 2);  // the gun's and the suit's equips, given in no frame here
	// Without the break, it passes; by frame alone the other items' equips would break it.
	rows.resize(rows.size() - 2);
	CHECK(Trace::Order(rows, give, equip, true).broke == 0);
	CHECK(Trace::Order(rows, give, equip, false).broke == 1);
}

TEST("EngineTrace: between counts our marks on the main thread inside each JobList_MainStep, entered to returned")
{
	const auto step = Index("JobList_MainStep");
	const auto disable = static_cast<std::uint16_t>(Trace::Probes::FindMark(static_cast<std::uint32_t>(Trace::MarkId::kDisable)));
	const auto queued = static_cast<std::uint16_t>(Trace::Probes::FindMark(static_cast<std::uint32_t>(Trace::MarkId::kReset3DQueued)));
	std::vector<Trace::Row> rows;
	std::uint64_t           seq = 0;
	const auto              add = [&](std::uint16_t a_probe, std::uint32_t a_frame, bool a_main, std::uint32_t a_extra) {
        rows.push_back({ .seq = seq++, .frame = a_frame, .extra = a_extra, .probe = a_probe, .main = a_main });
	};
	add(step, 0, true, 1);      // a return whose entry the ring no longer has: open, not a span
	add(disable, 0, true, 0);   // outside any span
	add(step, 1, true, 0);      // span 1
	add(queued, 1, false, 0);   // another thread's, in span 1's time: concurrent, not inside
	add(step, 1, false, 0);     // the step on another thread: not the anchor
	add(step, 1, true, 1);
	add(disable, 1, true, 0);   // between spans: fine
	add(step, 2, true, 0);      // span 2, split by the frame count
	add(disable, 2, true, 0);   // inside span 2, on the main thread
	add(step, 3, true, 1);
	add(step, 3, true, 0);      // entered, not returned yet: open
	const std::array<std::size_t, 2> ours{ disable, queued };
	const auto                       between = Trace::Inside(rows, step, ours);
	CHECK(between.spans == 2);
	CHECK(between.inside == 1);
	CHECK(between.concurrent == 1);
	CHECK(between.split == 1);
	CHECK(between.open == 2);
	CHECK(between.offMain == 1);
	CHECK(between.firstInside == std::optional<std::uint32_t>{ 2 });
	CHECK(Trace::Describe(between, "JobList_MainStep", {}) ==
		  "between JobList_MainStep spans=2 inside=1 concurrent=1 split=1 open=2 stale=0 offMain=1 firstInside=2 firstProbe=f4mp_disable dropped=0 lost=0 verdict=fail");

	// Without the inside row: a pass, but only with spans and a whole ring.
	std::erase_if(rows, [&](const Trace::Row& a_row) { return a_row.frame == 2 && a_row.probe == disable; });
	const auto clean = Trace::Inside(rows, step, ours);
	CHECK(Trace::Describe(clean, "JobList_MainStep", {}).ends_with("verdict=pass"));
	CHECK(Trace::Describe(clean, "JobList_MainStep", { .dropped = 1 }).ends_with("dropped=1 lost=0 verdict=unproven"));
	CHECK(Trace::Describe(Trace::Inside({}, step, ours), "JobList_MainStep", {}).ends_with("spans=0 inside=0 concurrent=0 split=0 open=0 stale=0 offMain=0 firstInside=none firstProbe=none dropped=0 lost=0 verdict=empty"));

	// A begin that never returned (an exception out of +BD7240) and isn't the last: every row after it looked inside,
	// so the check is unproven, not failed. The last begin, still open, is only a span in progress.
	std::vector<Trace::Row> stuck;
	std::uint64_t           n = 0;
	const auto              put = [&](std::uint16_t a_probe, std::uint32_t a_frame, std::uint32_t a_extra) {
        stuck.push_back({ .seq = n++, .frame = a_frame, .extra = a_extra, .probe = a_probe, .main = true });
	};
	put(step, 1, 0);  // never returns
	put(step, 2, 0);
	put(disable, 2, 0);
	put(step, 2, 1);
	put(step, 3, 0);  // in progress
	const auto abandoned = Trace::Inside(stuck, step, ours);
	CHECK(abandoned.stale == 1);
	CHECK(abandoned.open == 1);
	CHECK(Trace::Describe(abandoned, "JobList_MainStep", {}).ends_with("verdict=unproven"));
	stuck.erase(stuck.begin());
	const auto inProgress = Trace::Inside(stuck, step, ours);
	CHECK(inProgress.stale == 0);
	CHECK(inProgress.open == 1);
	CHECK(Trace::Describe(inProgress, "JobList_MainStep", {}).ends_with("verdict=fail"));
}

TEST("EngineTrace: window counts the listed rows of every thread written between one probe's row and the next of another")
{
	const auto anim = Index("TESAnim_Queue");
	const auto step = Index("JobList_MainStep");
	const auto drop = Index("Actor_Drop3D");
	const auto walk = Index("WalkJob_4C1A30");
	const auto frame = static_cast<std::uint16_t>(Trace::Probes::FindMark(static_cast<std::uint32_t>(Trace::MarkId::kFrame)));
	std::vector<Trace::Row> rows;
	std::uint64_t           seq = 0;
	const auto              add = [&](std::uint16_t a_probe, std::uint32_t a_frame, bool a_main, std::uint32_t a_extra = 0) {
        rows.push_back({ .seq = seq++, .frame = a_frame, .extra = a_extra, .probe = a_probe, .main = a_main });
	};
	add(drop, 0, true);       // before any open: early, not judged
	add(step, 0, false, 1);   // a close with no open: nothing
	add(anim, 1, false);      // window 1 opens (the serving thread)
	add(walk, 1, false);      // a worker's walk: inside
	add(step, 1, false, 0);   // the step entered: not a close
	add(anim, 1, false);      // a second open: the same window
	add(step, 1, false, 1);   // the step returned: window 1 closes
	add(frame, 1, true, 0);   // our frame, between windows
	add(drop, 1, true);       // our drop in it: outside
	add(frame, 1, true, 1);
	add(anim, 2, false);      // window 2
	add(frame, 2, true, 0);   // our frame inside it: counted
	add(drop, 2, true);       // and our drop: inside, whatever the thread
	add(frame, 2, true, 1);
	add(step, 3, false, 1);   // window 2 closes
	add(anim, 3, false);      // window 3, never closed: its rows pending
	add(drop, 3, true);
	const std::array<std::size_t, 1> ours{ drop };
	const auto                       w = Trace::Windows(rows, anim, step, ours);
	CHECK(w.windows == 2);
	CHECK(w.inside == 1);
	CHECK(w.outside == 1);
	CHECK(w.early == 1);
	CHECK(w.pending == 1);
	CHECK(w.open == 1);
	CHECK(w.frames == 1);
	CHECK(w.firstInside == std::optional<std::uint32_t>{ 2 });
	CHECK(w.firstOutside == std::optional<std::uint32_t>{ 1 });
	CHECK(Trace::Describe(w, "TESAnim_Queue", "JobList_MainStep", false, {}) ==
		  "window TESAnim_Queue JobList_MainStep windows=2 inside=1 outside=1 early=1 pending=1 open=1 frames=1 firstInside=2 firstProbe=Actor_Drop3D firstOutside=1 dropped=0 lost=0 verdict=fail");

	// Without the drop in window 2: a pass, with windows to judge and a whole ring only.
	std::erase_if(rows, [&](const Trace::Row& a_row) { return a_row.frame == 2 && a_row.probe == drop; });
	const auto clean = Trace::Windows(rows, anim, step, ours);
	CHECK(Trace::Describe(clean, "TESAnim_Queue", "JobList_MainStep", false, {}).ends_with("verdict=pass"));
	CHECK(Trace::Describe(clean, "TESAnim_Queue", "JobList_MainStep", false, { .lost = 2 }).ends_with("dropped=0 lost=2 verdict=unproven"));
	CHECK(Trace::Describe(Trace::Windows({}, anim, step, ours), "TESAnim_Queue", "JobList_MainStep", false, {}).ends_with("windows=0 inside=0 outside=0 early=0 pending=0 open=0 frames=0 firstInside=none firstProbe=none firstOutside=none dropped=0 lost=0 verdict=empty"));

	// outside: the check turns round, every listed row (the walks) inside a window; one walk outside is a fail, and none
	// inside at all is nothing judged.
	const std::array<std::size_t, 1> walks{ walk };
	CHECK(Trace::Describe(Trace::Windows(rows, anim, step, walks), "TESAnim_Queue", "JobList_MainStep", true, {}).ends_with("verdict=pass"));
	add(walk, 4, false);  // in window 3, still open: pending, not judged
	rows.insert(rows.begin() + 8, Trace::Row{ .seq = 100, .frame = 1, .probe = walk });  // a walk between windows 1 and 2
	const auto stray = Trace::Windows(rows, anim, step, walks);
	CHECK(stray.outside == 1);
	CHECK(stray.pending == 1);
	CHECK(Trace::Describe(stray, "TESAnim_Queue", "JobList_MainStep", true, {}).starts_with("window TESAnim_Queue JobList_MainStep outside windows=2 inside=1 outside=1"));
	CHECK(Trace::Describe(stray, "TESAnim_Queue", "JobList_MainStep", true, {}).ends_with("verdict=fail"));
	const std::array<std::size_t, 1> none{ frame };
	CHECK(Trace::Describe(Trace::Windows({}, anim, step, none), "a", "b", true, {}).ends_with("verdict=empty"));
}

TEST("EngineTrace: window reads our frames against the walk both ways, as 917.plan asks")
{
	const auto step = Index("JobList_MainStep");
	const auto walk = Index("WalkJob_4C1A30");
	const auto drop = Index("Actor_Drop3D");
	const auto frame = static_cast<std::uint16_t>(Trace::Probes::FindMark(static_cast<std::uint32_t>(Trace::MarkId::kFrame)));
	std::vector<Trace::Row> rows;
	std::uint64_t           seq = 0;
	const auto              add = [&](std::uint16_t a_probe, std::uint32_t a_frame, bool a_main, std::uint32_t a_extra = 0) {
        rows.push_back({ .seq = seq++, .frame = a_frame, .extra = a_extra, .probe = a_probe, .main = a_main });
	};
	// Two serving cycles' walks, each ended by +BD7240's return, and our frames between them.
	add(walk, 1, false);
	add(walk, 1, false);
	add(step, 1, false, 0);
	add(step, 1, false, 1);
	add(frame, 1, true, 0);
	add(drop, 1, true);
	add(frame, 1, true, 1);
	add(walk, 2, false);
	add(step, 2, false, 0);
	add(step, 2, false, 1);
	add(frame, 2, true, 0);
	add(frame, 2, true, 1);
	const std::array<std::size_t, 1> walks{ walk };
	const std::array<std::size_t, 1> frames{ frame };
	const std::array<std::size_t, 1> drops{ drop };
	// A frame's begin and end open and close its own window (the same probe both ways).
	const auto inFrames = Trace::Windows(rows, frame, frame, walks);
	CHECK(inFrames.windows == 2);
	CHECK(inFrames.inside == 0);
	CHECK(inFrames.early == 2);  // the first cycle's walks, before our first frame
	CHECK(Trace::Describe(inFrames, "f4mp_frame", "f4mp_frame", false, {}).ends_with("verdict=pass"));
	const auto acrossWalks = Trace::Windows(rows, walk, step, frames);
	CHECK(acrossWalks.windows == 2);
	CHECK(acrossWalks.inside == 0);
	CHECK(acrossWalks.frames == 0);
	CHECK(Trace::Describe(acrossWalks, "WalkJob_4C1A30", "JobList_MainStep", false, {}).ends_with("verdict=pass"));
	CHECK(Trace::Describe(Trace::Windows(rows, frame, frame, drops), "f4mp_frame", "f4mp_frame", true, {}).ends_with("outside=0 early=0 pending=0 open=0 frames=0 firstInside=1 firstProbe=Actor_Drop3D firstOutside=none dropped=0 lost=0 verdict=pass"));

	// A frame of ours begun while a walk runs, and a walk begun inside our frame: each read as inside.
	rows.insert(rows.begin() + 1, Trace::Row{ .seq = 100, .frame = 1, .extra = 0, .probe = frame, .main = true });
	rows.insert(rows.begin() + 2, Trace::Row{ .seq = 101, .frame = 1, .extra = 1, .probe = frame, .main = true });
	const auto raced = Trace::Windows(rows, walk, step, frames);
	CHECK(raced.inside == 2);
	CHECK(raced.frames == 1);
	CHECK(Trace::Describe(raced, "WalkJob_4C1A30", "JobList_MainStep", false, {}).ends_with("verdict=fail"));
	add(frame, 3, true, 0);
	add(walk, 3, false);
	add(frame, 3, true, 1);
	const auto walkedIn = Trace::Windows(rows, frame, frame, walks);
	CHECK(walkedIn.inside == 1);
	CHECK(Trace::Describe(walkedIn, "f4mp_frame", "f4mp_frame", false, {}).ends_with("verdict=fail"));
}

TEST("EngineTrace: the dump's lines and rows read as a rig plan's regexes expect")
{
	Trace::Stats s{ .calls = 12, .main = 10, .other = 2, .filtered = 3, .first = 4501, .last = 4620, .threads = 2 };
	CHECK(Trace::Line("Actor_Reset3D", "on", s, 12) == "EngineTrace: Actor_Reset3D on calls=12 main=10 other=2 threads=2 frames=4501-4620 filtered=3 ring=12");
	CHECK(Trace::Line("JobList_Wait", "off", Trace::Stats{}, 0) == "EngineTrace: JobList_Wait off calls=0 main=0 other=0 threads=0 frames=none filtered=0 ring=0");
	s.moreThreads = true;
	CHECK(Trace::Line("X", "on", s, 0).find("threads=2+ ") != std::string::npos);
	const Trace::Row row{ .seq = 5, .frame = 77, .thread = 1234, .tag = 0xFF000801, .extra = 3, .probe = Index("TESQuest_SetStage"), .main = true };
	CHECK(Trace::CsvRow(row) == "5,77,TESQuest_SetStage,1234,1,FF000801,3");
	CHECK(Trace::CSV_HEADER == "seq,frame,probe,thread,main,tag,extra");
}

TEST("EngineTrace: probe lists and form IDs as the command takes them")
{
	CHECK(Trace::ParseProbes("all")->size() == COUNT);
	const auto two = Trace::ParseProbes("Actor_Reset3D,JobList_Wait,Actor_Reset3D");
	REQUIRE(two);
	CHECK(two->size() == 2);
	std::string bad;
	CHECK(!Trace::ParseProbes("Actor_Reset3D,Nope", &bad));
	CHECK(bad == "Nope");
	CHECK(!Trace::ParseProbes(",", &bad));
	CHECK(bad.empty());
	CHECK(Trace::ParseFormId("FF000801") == std::optional<std::uint32_t>{ 0xFF000801 });
	CHECK(Trace::ParseFormId("0x14") == std::optional<std::uint32_t>{ 0x14 });
	CHECK(!Trace::ParseFormId("0"));
	CHECK(!Trace::ParseFormId("xyz"));
	CHECK(!Trace::ParseFormId("123456789"));
}

TEST("EngineTrace: a mark's F4SE message is read only at its type, length and version")
{
	const Trace::MarkMessage sent{ .mark = static_cast<std::uint32_t>(Trace::MarkId::kDisable), .tag = 0xFF000801, .extra = 0 };
	const auto               read = Trace::ReadMark(Trace::MARK_MESSAGE, &sent, sizeof(sent));
	REQUIRE(read);
	CHECK(read->mark == 2);
	CHECK(read->tag == 0xFF000801);
	CHECK(!Trace::ReadMark(Trace::MARK_MESSAGE + 1, &sent, sizeof(sent)));
	CHECK(!Trace::ReadMark(Trace::MARK_MESSAGE, &sent, sizeof(sent) - 1));
	CHECK(!Trace::ReadMark(Trace::MARK_MESSAGE, nullptr, sizeof(sent)));
	Trace::MarkMessage later = sent;
	later.version = 2;
	CHECK(!Trace::ReadMark(Trace::MARK_MESSAGE, &later, sizeof(later)));
	// The numbers are the senders': fixed.
	static_assert(static_cast<std::uint32_t>(Trace::MarkId::kFrame) == 1);
	static_assert(static_cast<std::uint32_t>(Trace::MarkId::kDrop3DRelease) == 5);
	static_assert(static_cast<std::uint32_t>(Trace::MarkId::kFriendsBlow) == 6);
	static_assert(static_cast<std::uint32_t>(Trace::MarkId::kWsRequest) == 7);
	static_assert(static_cast<std::uint32_t>(Trace::MarkId::kMapApply) == 14);
	static_assert(Trace::MARK_MESSAGE == 0x4B4D5254);
}
