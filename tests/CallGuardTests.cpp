#include "Test.h"

#include "CallGuard.h"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef F4MP_CALL_GUARD
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	include <winsock2.h>
#	include <windows.h>
#endif

using namespace std::string_view_literals;

TEST("call guard: a mask names its registers, the general ones first, then xmm, then the thunk's own copies")
{
	CHECK(CallGuard::RegisterNames(0).empty());
	CHECK(CallGuard::RegisterNames(1u << 5) == "r13");
	CHECK(CallGuard::RegisterNames((1u << 9) | (1u << 0)) == "rbx, xmm7");
	CHECK(CallGuard::RegisterNames((1u << 17) | (1u << 7) | (1u << 8)) == "r15, xmm6, xmm15");
	CHECK(CallGuard::RegisterNames(1u << (CallGuard::COPY_FIRST_BIT + 5)) == "the thunk's copy of r13");
}

TEST("call guard: a hook's jump at a function's start is read where it leads, and an ordinary start is no jump")
{
	using Kind = CallGuard::Jump::Kind;
	// jmp rel32, forwards and backwards
	{
		const std::array<std::uint8_t, 16> code{ 0xE9, 0x10, 0x00, 0x00, 0x00 };
		const auto                         jump = CallGuard::DecodeJump(code, 0x1000);
		CHECK(jump.kind == Kind::kDirect);
		CHECK(jump.target == 0x1015);
	}
	{
		const std::array<std::uint8_t, 16> code{ 0xE9, 0xFB, 0xFF, 0xFF, 0xFF };
		CHECK(CallGuard::DecodeJump(code, 0x1000).target == 0x1000);
	}
	// jmp rel8
	{
		const std::array<std::uint8_t, 16> code{ 0xEB, 0xFE };
		const auto                         jump = CallGuard::DecodeJump(code, 0x2000);
		CHECK(jump.kind == Kind::kDirect);
		CHECK(jump.target == 0x2000);
	}
	// jmp qword ptr [rip+20h], plain and with REX.W: where the pointer is
	{
		const std::array<std::uint8_t, 16> code{ 0xFF, 0x25, 0x20, 0x00, 0x00, 0x00 };
		const auto                         jump = CallGuard::DecodeJump(code, 0x3000);
		CHECK(jump.kind == Kind::kIndirect);
		CHECK(jump.target == 0x3026);
	}
	{
		const std::array<std::uint8_t, 16> code{ 0x48, 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
		const auto                         jump = CallGuard::DecodeJump(code, 0x3000);
		CHECK(jump.kind == Kind::kIndirect);
		CHECK(jump.target == 0x3007);
	}
	// mov rax, imm64; jmp rax
	{
		const std::array<std::uint8_t, 16> code{ 0x48, 0xB8, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0xFF, 0xE0 };
		const auto                         jump = CallGuard::DecodeJump(code, 0x4000);
		CHECK(jump.kind == Kind::kDirect);
		CHECK(jump.target == 0x1122334455667788);
	}
	// mov r11, imm64; jmp r11
	{
		const std::array<std::uint8_t, 16> code{ 0x49, 0xBB, 0x00, 0x10, 0x00, 0x00, 0xFC, 0x7F, 0x00, 0x00, 0x41, 0xFF, 0xE3 };
		const auto                         jump = CallGuard::DecodeJump(code, 0x4000);
		CHECK(jump.kind == Kind::kDirect);
		CHECK(jump.target == 0x7FFC00001000);
	}
	// push low; mov dword ptr [rsp+4], high; ret
	{
		const std::array<std::uint8_t, 16> code{ 0x68, 0x00, 0x20, 0x00, 0x00, 0xC7, 0x44, 0x24, 0x04, 0xFD, 0x7F, 0x00, 0x00, 0xC3 };
		const auto                         jump = CallGuard::DecodeJump(code, 0x5000);
		CHECK(jump.kind == Kind::kDirect);
		CHECK(jump.target == 0x7FFD00002000);
	}
	// an ordinary prologue (mov [rsp+8], rbx; push rdi), a lone byte, nothing
	{
		const std::array<std::uint8_t, 16> code{ 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57 };
		CHECK(CallGuard::DecodeJump(code, 0x6000).kind == Kind::kNone);
		const std::array<std::uint8_t, 1> one{ 0xE9 };
		CHECK(CallGuard::DecodeJump(one, 0x6000).kind == Kind::kNone);
		CHECK(CallGuard::DecodeJump({}, 0x6000).kind == Kind::kNone);
	}
	// a jmp rel32 cut short is no jump
	{
		const std::array<std::uint8_t, 3> code{ 0xE9, 0x10, 0x00 };
		CHECK(CallGuard::DecodeJump(code, 0x1000).kind == Kind::kNone);
	}
}

TEST("call guard: the crash report's lines fit any buffer, cut at its end")
{
	std::array<char, 8> small{};
	const auto          n = CallGuard::SummaryInto(small);
	CHECK(n < small.size());
	CHECK(small[n] == '\0');
	CHECK(CallGuard::SummaryInto({}) == 0);
}

#ifdef F4MP_CALL_GUARD
extern "C" std::uint64_t F4MP_TestClobber(std::uint64_t a_which);
extern "C" std::uint64_t F4MP_TestCallChecked(void* a_function, std::uint64_t a_argument);
extern "C" double        F4MP_TestClobberDouble(double a_value);

namespace
{
	std::uint64_t Sum12(std::uint64_t a, std::uint64_t b, std::uint64_t c, std::uint64_t d, std::uint64_t e, std::uint64_t f, std::uint64_t g, std::uint64_t h,
		std::uint64_t i, std::uint64_t j, std::uint64_t k, std::uint64_t l)
	{
		return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + 8 * h + 9 * i + 10 * j + 11 * k + 12 * l;
	}

	double Mix(double a_a, std::uint64_t a_b, float a_c, double a_d, double a_e, std::uint64_t a_f)
	{
		return a_a * 2 + static_cast<double>(a_b) + a_c * 4 + a_d * 8 + a_e * 16 + static_cast<double>(a_f) * 32;
	}

	std::uint64_t Throws(std::uint64_t a_value)
	{
		if (a_value != 0) {
			throw std::runtime_error("from the target");
		}
		return 0;
	}

	std::uint64_t Nested(std::uint64_t a_value);

	using Fn1 = std::uint64_t (*)(std::uint64_t);
	Fn1 nestedInner = nullptr;

	std::uint64_t Nested(std::uint64_t a_value)
	{
		return nestedInner(a_value) + 100;
	}

	std::optional<CallGuard::Detection> Find(std::string_view a_name)
	{
		for (auto& detection : CallGuard::Detections()) {
			if (detection.name == a_name) {
				return detection;
			}
		}
		return std::nullopt;
	}
}

TEST("call guard: the thunk's stubs are laid out as built, so the guard is in")
{
	CHECK(CallGuard::Ready());
}

TEST("call guard: a function that breaks the calling convention does break it when called without the guard")
{
	CHECK(F4MP_TestCallChecked(reinterpret_cast<void*>(&F4MP_TestClobber), 0) == (1u << 5));                 // r13
	CHECK(F4MP_TestCallChecked(reinterpret_cast<void*>(&F4MP_TestClobber), 1) == (1u << 0));                 // rbx
	CHECK(F4MP_TestCallChecked(reinterpret_cast<void*>(&F4MP_TestClobber), 2) == (1u << 9));                 // xmm7
	CHECK(F4MP_TestCallChecked(reinterpret_cast<void*>(&F4MP_TestClobber), 3) == ((1u << 4) | (1u << 7)));  // r12, r15
}

TEST("call guard: through the guard every register comes back as it was, and the call is named with what it changed")
{
	REQUIRE(CallGuard::Ready());
	const auto stub = CallGuard::Wrap(reinterpret_cast<void*>(&F4MP_TestClobber), "tests!Clobber");
	REQUIRE(stub != reinterpret_cast<void*>(&F4MP_TestClobber));
	CHECK(!Find("tests!Clobber"));

	CHECK(F4MP_TestCallChecked(stub, 0) == 0);
	CHECK(F4MP_TestCallChecked(stub, 1) == 0);
	CHECK(F4MP_TestCallChecked(stub, 2) == 0);
	CHECK(F4MP_TestCallChecked(stub, 3) == 0);
	// Called from C++ too: the result passes, and the caller's own registers (whatever the compiler kept there) hold.
	std::uint64_t kept = 0x5EED;
	for (std::uint64_t which = 0; which < 4; ++which) {
		kept = kept * 31 + reinterpret_cast<Fn1>(stub)(which);
	}
	CHECK(kept == ((((0x5EEDull * 31 + 1) * 31 + 2) * 31 + 3) * 31 + 4));

	const auto found = Find("tests!Clobber");
	REQUIRE(found);
	CHECK(found->mask == ((1u << 5) | (1u << 0) | (1u << 9) | (1u << 4) | (1u << 7)));
	// 4 from the checked calls; the C++ calls add one each only where the register the clobber zeroes did not hold 0
	// already (the compiler's choice), so 4 to 8 in all.
	CHECK(found->count >= 4);
	CHECK(found->count <= 8);

	std::array<char, 4096> text{};
	const std::string_view summary{ text.data(), CallGuard::SummaryInto(text) };
	CHECK(summary.find(std::format("Call guard: tests!Clobber came back with rbx, r12, r13, r15, xmm7 changed ({} times; put back each time).", found->count)) != std::string_view::npos);

	bool shown = false;
	while (const auto note = CallGuard::TakeUnshown()) {
		shown = shown || *note == "tests!Clobber (rbx, r12, r13, r15, xmm7)";
	}
	CHECK(shown);
	CHECK(!CallGuard::TakeUnshown());
}

TEST("call guard: a call that keeps the convention goes through unseen")
{
	REQUIRE(CallGuard::Ready());
	const auto stub = CallGuard::Wrap(reinterpret_cast<void*>(&Throws), "tests!Plain");
	CHECK(F4MP_TestCallChecked(stub, 0) == 0);
	CHECK(reinterpret_cast<Fn1>(stub)(0) == 0);
	CHECK(!Find("tests!Plain"));
}

TEST("call guard: arguments on the stack and in xmm registers, and the results, pass through the thunk")
{
	REQUIRE(CallGuard::Ready());
	const auto sum = reinterpret_cast<decltype(&Sum12)>(CallGuard::Wrap(reinterpret_cast<void*>(&Sum12), "tests!Sum12"));
	REQUIRE(sum != &Sum12);
	CHECK(sum(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12) == Sum12(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12));
	CHECK(sum(0x100000000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x7) == 0x100000000 + 12 * 7);

	const auto mix = reinterpret_cast<decltype(&Mix)>(CallGuard::Wrap(reinterpret_cast<void*>(&Mix), "tests!Mix"));
	REQUIRE(mix != &Mix);
	CHECK(mix(1.5, 2, 0.25f, 3.0, 4.0, 5) == Mix(1.5, 2, 0.25f, 3.0, 4.0, 5));
}

TEST("call guard: a float result passes through a call that is reported (the report's own code uses xmm0)")
{
	REQUIRE(CallGuard::Ready());
	// A log sink that does floating-point work of its own, as a formatter may.
	static double sinkWork = 0;
	CallGuard::SetLog([](bool, std::string_view a_line) {
		const auto text = std::format("{:.3f}", static_cast<double>(a_line.size()) / 7.0);
		sinkWork = std::stod(text) * 3.25;
	});
	const auto stub = reinterpret_cast<double (*)(double)>(CallGuard::Wrap(reinterpret_cast<void*>(&F4MP_TestClobberDouble), "tests!ClobberDouble"));
	REQUIRE(stub != &F4MP_TestClobberDouble);
	CHECK(stub(1.25) == 2.5);  // the first time: logged
	CHECK(sinkWork != 0);
	CHECK(stub(-3.5) == -7.0);
	CallGuard::SetLog(nullptr);
	const auto found = Find("tests!ClobberDouble");
	REQUIRE(found);
	CHECK(found->mask == (1u << 5));
	while (CallGuard::TakeUnshown()) {
	}
}

TEST("call guard: an exception thrown by the target goes through the thunk to the caller")
{
	REQUIRE(CallGuard::Ready());
	const auto stub = reinterpret_cast<Fn1>(CallGuard::Wrap(reinterpret_cast<void*>(&Throws), "tests!Throws"));
	bool       caught = false;
	try {
		stub(1);
	} catch (const std::runtime_error& e) {
		caught = std::string_view{ e.what() } == "from the target";
	}
	CHECK(caught);
	CHECK(stub(0) == 0);  // and the slot still works after
}

TEST("call guard: a guarded call may make another guarded call, and each puts its own registers back")
{
	REQUIRE(CallGuard::Ready());
	nestedInner = reinterpret_cast<Fn1>(CallGuard::Wrap(reinterpret_cast<void*>(&F4MP_TestClobber), "tests!NestedInner"));
	const auto outer = CallGuard::Wrap(reinterpret_cast<void*>(&Nested), "tests!NestedOuter");
	CHECK(F4MP_TestCallChecked(outer, 0) == 0);
	CHECK(reinterpret_cast<Fn1>(outer)(1) == 102);
	CHECK(Find("tests!NestedInner"));
	CHECK(!Find("tests!NestedOuter"));  // the inner guard put r13 back before the outer one looked
	nestedInner = nullptr;
}

TEST("call guard: a module's imports from a DLL go through the guard, an import by ordinal named from the DLL's exports")
{
	REQUIRE(CallGuard::Ready());
	// This file calls ntohs, so the test program imports it from ws2_32 (by ordinal, as the Windows SDK's import library has it).
	CHECK(ntohs(0x1234) == 0x3412);
	const std::array<std::string_view, 1> only{ "ntohs"sv };
	const auto                            module = GetModuleHandleW(nullptr);
	CHECK(CallGuard::GuardImports(module, "WS2_32.dll", only) == 1);
	CHECK(CallGuard::GuardImports(module, "ws2_32.dll", only) == 0);  // already through the guard
	const auto names = CallGuard::Names();
	CHECK(std::ranges::find(names, "ws2_32.dll!ntohs") != names.end());
	CHECK(ntohs(0x1234) == 0x3412);
	CHECK(htons(0xABCD) == 0xCDAB);  // not asked for: left as it was
	CHECK(!Find("ws2_32.dll!ntohs"));
	// Windows' own ntohs, called from our import table: no hook to tell of.
	for (const auto& line : CallGuard::CheckHooks()) {
		CHECK(line.find("ntohs") == std::string::npos);
	}
	CHECK(CallGuard::GuardImports(module, "no-such.dll") == 0);
	CHECK(CallGuard::GuardImports(nullptr, "ws2_32.dll") == 0);
}
#endif
