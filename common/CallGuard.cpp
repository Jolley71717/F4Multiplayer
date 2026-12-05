#include "CallGuard.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <format>
#include <mutex>

#ifdef F4MP_CALL_GUARD
#include <windows.h>
#endif

namespace CallGuard
{
	namespace
	{
		using LogFn = void (*)(bool, std::string_view);

		constexpr std::size_t NAME_SIZE = 96;
		constexpr std::size_t HOOKS_SIZE = 1536;

		// Fixed storage, so the crash report reads it with no allocation and no lock.
		std::array<std::array<char, NAME_SIZE>, SLOTS> names{};
		std::array<std::atomic<std::uint32_t>, SLOTS>  masks{};
		std::array<std::atomic<std::uint32_t>, SLOTS>  counts{};
		std::array<std::atomic<std::uint32_t>, SLOTS>  firstSeen{};  // 1 + the order it was first seen in; 0: never
		std::array<std::atomic<bool>, SLOTS>           shown{};
		std::atomic<std::uint32_t>                     seenOrder{ 0 };
		std::atomic<std::uint32_t>                     used{ 0 };     // slots taken
		std::atomic<int>                               state{ 0 };    // 0 not checked yet, 1 ready, -1 off
		std::array<char, HOOKS_SIZE>                   hookText{};    // CheckHooks' last lines, '\n' after each
		std::atomic<LogFn>                             logSink{ nullptr };

		std::string_view NameOf(std::size_t a_slot)
		{
			return { names[a_slot].data() };
		}

		// Appends to a fixed buffer, cutting at its end; for the crash report.
		struct Writer
		{
			std::span<char> out;
			std::size_t     at = 0;

			void Add(std::string_view a_text)
			{
				for (const char c : a_text) {
					if (at + 1 >= out.size()) {
						return;
					}
					out[at++] = c;
				}
			}

			void AddDec(std::uint32_t a_value)
			{
				char        digits[12];
				std::size_t n = 0;
				do {
					digits[n++] = static_cast<char>('0' + a_value % 10);
					a_value /= 10;
				} while (a_value != 0);
				while (n > 0) {
					Add({ &digits[--n], 1 });
				}
			}

			void AddRegisters(std::uint32_t a_mask)
			{
				bool first = true;
				const auto sep = [&] {
					if (!first) {
						Add(", ");
					}
					first = false;
				};
				for (std::uint32_t bit = 0; bit < GENERAL.size(); ++bit) {
					if (a_mask & (1u << bit)) {
						sep();
						Add(GENERAL[bit]);
					}
				}
				for (std::uint32_t n = 0; n < 10; ++n) {
					if (a_mask & (1u << (XMM_FIRST_BIT + n))) {
						sep();
						Add("xmm");
						AddDec(6 + n);
					}
				}
				for (std::uint32_t bit = 0; bit < GENERAL.size(); ++bit) {
					if (a_mask & (1u << (COPY_FIRST_BIT + bit))) {
						sep();
						Add("the thunk's copy of ");
						Add(GENERAL[bit]);
					}
				}
			}
		};

	}

	void SetLog(void (*a_log)(bool a_warn, std::string_view a_line))
	{
		logSink = a_log;
	}

	std::vector<std::string> Names()
	{
		std::vector<std::string> out;
		const auto               n = used.load(std::memory_order_acquire);
		for (std::size_t slot = 0; slot < n && slot < SLOTS; ++slot) {
			out.emplace_back(NameOf(slot));
		}
		return out;
	}

	std::vector<Detection> Detections()
	{
		std::vector<std::pair<std::uint32_t, std::size_t>> order;
		for (std::size_t slot = 0; slot < SLOTS; ++slot) {
			if (const auto seen = firstSeen[slot].load(std::memory_order_acquire)) {
				order.emplace_back(seen, slot);
			}
		}
		std::ranges::sort(order);
		std::vector<Detection> out;
		for (const auto& [seen, slot] : order) {
			out.push_back({ std::string{ NameOf(slot) }, masks[slot].load(std::memory_order_relaxed), counts[slot].load(std::memory_order_relaxed) });
		}
		return out;
	}

	std::optional<std::string> TakeUnshown()
	{
		std::uint32_t best = 0;
		std::size_t   bestSlot = SLOTS;
		for (std::size_t slot = 0; slot < SLOTS; ++slot) {
			const auto seen = firstSeen[slot].load(std::memory_order_acquire);
			if (seen != 0 && !shown[slot].load(std::memory_order_relaxed) && (best == 0 || seen < best)) {
				best = seen;
				bestSlot = slot;
			}
		}
		if (bestSlot == SLOTS || shown[bestSlot].exchange(true)) {
			return std::nullopt;
		}
		return std::format("{} ({})", NameOf(bestSlot), RegisterNames(masks[bestSlot].load(std::memory_order_relaxed)));
	}

	std::size_t SummaryInto(std::span<char> a_out)
	{
		if (a_out.empty()) {
			return 0;
		}
		Writer w{ a_out };
		const auto ready = state.load(std::memory_order_acquire);
		if (ready != 1) {
			w.Add(ready == 0 ? "Call guard: not in.\n" : "Call guard: off.\n");
		} else {
			bool any = false;
			for (std::size_t slot = 0; slot < SLOTS; ++slot) {
				if (firstSeen[slot].load(std::memory_order_acquire) == 0) {
					continue;
				}
				any = true;
				w.Add("Call guard: ");
				w.Add(NameOf(slot));
				w.Add(" came back with ");
				w.AddRegisters(masks[slot].load(std::memory_order_relaxed));
				w.Add(" changed (");
				w.AddDec(counts[slot].load(std::memory_order_relaxed));
				w.Add(" times; put back each time).\n");
			}
			if (!any) {
				w.Add("Call guard: on (");
				w.AddDec(used.load(std::memory_order_relaxed));
				w.Add(" functions of Windows and Steam checked at every call); none came back with a register changed.\n");
			}
		}
		for (std::size_t i = 0; i < hookText.size() && hookText[i] != '\0'; ++i) {
			w.Add({ &hookText[i], 1 });
		}
		a_out[w.at] = '\0';
		return w.at;
	}

#ifdef F4MP_CALL_GUARD
	namespace
	{
		std::mutex               installLock;
		std::vector<std::string> lastHooks;  // CheckHooks' last lines; under installLock

		void CopyName(std::string_view a_name, std::array<char, NAME_SIZE>& a_out)
		{
			const auto n = (std::min)(a_name.size(), a_out.size() - 1);
			std::memcpy(a_out.data(), a_name.data(), n);
			a_out[n] = '\0';
		}

		// What a register's value was or is, without the value: the log is posted publicly.
		std::string_view Kind(std::uint64_t a_value)
		{
			if (a_value == 0) {
				return "0";
			}
			if (a_value < 0x10000) {
				return "a small number";
			}
			if (a_value >= 0x800000000000) {
				return "no user-mode address";
			}
			return "an address or a number";
		}

		bool StubsAsBuilt();

		std::uint8_t* StubOf(std::size_t a_slot);

		std::wstring WindowsFolder()
		{
			wchar_t     path[MAX_PATH];
			const auto  n = GetWindowsDirectoryW(path, MAX_PATH);
			std::wstring out{ path, n < MAX_PATH ? n : 0 };
			if (!out.empty() && out.back() != L'\\') {
				out += L'\\';
			}
			return out;
		}

		struct Module
		{
			HMODULE     handle = nullptr;
			std::string name;    // the file's name, no folder
			bool        system = false;  // under the Windows folder (System32, WinSxS...)
		};

		Module ModuleAt(const void* a_address)
		{
			Module  out;
			HMODULE module = nullptr;
			if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(a_address), &module) || !module) {
				return out;
			}
			out.handle = module;
			wchar_t    path[1024];
			const auto n = GetModuleFileNameW(module, path, 1024);
			if (n == 0 || n >= 1024) {
				out.name = "a module";
				return out;
			}
			const std::wstring_view full{ path, n };
			static const auto       windows = WindowsFolder();
			out.system = !windows.empty() && full.size() > windows.size() && CompareStringOrdinal(full.data(), static_cast<int>(windows.size()), windows.data(), static_cast<int>(windows.size()), TRUE) == CSTR_EQUAL;
			const auto slash = full.find_last_of(L"\\/");
			const auto file = slash == std::wstring_view::npos ? full : full.substr(slash + 1);
			for (const wchar_t c : file) {
				out.name += c < 0x80 ? static_cast<char>(c) : '?';
			}
			return out;
		}

		// A function's first bytes, read where they may not be (a hook's half-written jump, an unmapped page).
		bool ReadCode(const void* a_address, std::uint8_t (&a_out)[16])
		{
			__try {
				std::memcpy(a_out, a_address, sizeof(a_out));
				return true;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}

		bool ReadPointer(std::uint64_t a_address, std::uint64_t& a_out)
		{
			__try {
				a_out = *reinterpret_cast<const std::uint64_t*>(a_address);
				return true;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}

		// Where a_target's call really goes: the module a jump at its start leads into, when that is another module, or code
		// outside any module (a hook's trampoline). "" when it stays in a_target's own module or in Windows' own code.
		std::string HookOf(const void* a_target)
		{
			const auto    home = ModuleAt(a_target);
			std::uint64_t at = reinterpret_cast<std::uint64_t>(a_target);
			for (int hop = 0; hop < 4; ++hop) {
				std::uint8_t code[16];
				if (!ReadCode(reinterpret_cast<const void*>(at), code)) {
					return {};
				}
				const auto jump = DecodeJump(code, at);
				if (jump.kind == Jump::Kind::kNone) {
					return {};
				}
				std::uint64_t next = jump.target;
				if (jump.kind == Jump::Kind::kIndirect && !ReadPointer(jump.target, next)) {
					return {};
				}
				const auto there = ModuleAt(reinterpret_cast<const void*>(next));
				if (!there.handle) {
					return "jumps to code made at runtime, outside any module (a hook's)";
				}
				if (there.handle != home.handle && !there.system) {
					return std::format("jumps into {} (a hook)", there.name);
				}
				at = next;
			}
			return {};
		}

		// The name a_module exports a_ordinal under, or "ordinal n".
		std::string ExportName(HMODULE a_module, std::uint16_t a_ordinal)
		{
			const auto base = reinterpret_cast<const std::uint8_t*>(a_module);
			if (!base) {
				return std::format("ordinal {}", a_ordinal);
			}
			const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
			const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
			const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
			if (dir.VirtualAddress == 0) {
				return std::format("ordinal {}", a_ordinal);
			}
			const auto exports = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + dir.VirtualAddress);
			const auto index = static_cast<DWORD>(a_ordinal) - exports->Base;
			const auto nameRvas = reinterpret_cast<const DWORD*>(base + exports->AddressOfNames);
			const auto nameOrdinals = reinterpret_cast<const WORD*>(base + exports->AddressOfNameOrdinals);
			for (DWORD i = 0; i < exports->NumberOfNames; ++i) {
				if (nameOrdinals[i] == index) {
					return reinterpret_cast<const char*>(base + nameRvas[i]);
				}
			}
			return std::format("ordinal {}", a_ordinal);
		}

		std::string Lower(std::string_view a_text)
		{
			std::string out{ a_text };
			for (auto& c : out) {
				if (c >= 'A' && c <= 'Z') {
					c = static_cast<char>(c - 'A' + 'a');
				}
			}
			return out;
		}

		// Every import slot the guard put in, with what it was before, for CheckHooks.
		struct Guarded
		{
			std::size_t slot;
			void*       original;
		};
		std::vector<Guarded> guarded;  // under installLock

		// Takes a slot for a_target. Under installLock.
		void* TakeSlot(void* a_target, std::string_view a_name, std::size_t& a_slot)
		{
			const auto slot = used.load(std::memory_order_relaxed);
			if (slot >= SLOTS) {
				return nullptr;
			}
			CopyName(a_name, names[slot]);
			F4MP_CallGuardTargets[slot] = a_target;
			used.store(slot + 1, std::memory_order_release);
			a_slot = slot;
			return StubOf(slot);
		}
	}

	bool Ready()
	{
		auto now = state.load(std::memory_order_acquire);
		if (now == 0) {
			int expected = 0;
			state.compare_exchange_strong(expected, StubsAsBuilt() ? 1 : -1);
			now = state.load(std::memory_order_acquire);
		}
		return now == 1;
	}

	void Disable()
	{
		state = -1;
	}

	void* Wrap(void* a_target, std::string_view a_name)
	{
		if (!a_target || !Ready()) {
			return a_target;
		}
		std::scoped_lock l{ installLock };
		// The same function wrapped again (a lookup retried) keeps its slot.
		const auto taken = used.load(std::memory_order_relaxed);
		for (std::size_t slot = 0; slot < taken; ++slot) {
			if (F4MP_CallGuardTargets[slot] == a_target && NameOf(slot) == a_name.substr(0, NAME_SIZE - 1)) {
				return StubOf(slot);
			}
		}
		std::size_t slot = 0;
		const auto  stub = TakeSlot(a_target, a_name, slot);
		return stub ? stub : a_target;
	}

	std::size_t GuardImports(void* a_module, std::string_view a_dll, std::span<const std::string_view> a_names)
	{
		if (!a_module || !Ready()) {
			return 0;
		}
		std::scoped_lock l{ installLock };
		const auto       base = static_cast<std::uint8_t*>(a_module);
		const auto       dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
		if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
			return 0;
		}
		const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
		if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
			return 0;
		}
		const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
		if (dir.VirtualAddress == 0) {
			return 0;
		}
		const auto  dllLower = Lower(a_dll);
		std::size_t done = 0;
		for (auto desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); desc->Name != 0; ++desc) {
			const std::string_view library{ reinterpret_cast<const char*>(base + desc->Name) };
			if (Lower(library) != dllLower || desc->FirstThunk == 0) {
				continue;
			}
			const auto exporter = GetModuleHandleA(std::string{ library }.c_str());
			const auto lookup = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
			const auto slots = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + desc->FirstThunk);
			for (std::size_t i = 0; lookup[i].u1.AddressOfData != 0; ++i) {
				std::string function;
				if (IMAGE_SNAP_BY_ORDINAL64(lookup[i].u1.Ordinal)) {
					function = ExportName(exporter, static_cast<std::uint16_t>(IMAGE_ORDINAL64(lookup[i].u1.Ordinal)));
				} else {
					function = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + lookup[i].u1.AddressOfData)->Name;
				}
				if (!a_names.empty() && std::ranges::find(a_names, std::string_view{ function }) == a_names.end()) {
					continue;
				}
				auto&      entry = slots[i].u1.Function;
				const auto original = reinterpret_cast<void*>(entry);
				// Already ours (a second call): left as it is.
				if (!original || (original >= StubOf(0) && original < StubOf(SLOTS))) {
					continue;
				}
				std::size_t slot = 0;
				const auto  stub = TakeSlot(original, std::format("{}!{}", Lower(library), function), slot);
				if (!stub) {
					return done;
				}
				DWORD protection = 0;
				if (!VirtualProtect(&entry, sizeof(entry), PAGE_READWRITE, &protection)) {
					continue;  // the slot stays taken, unused
				}
				InterlockedExchangePointer(reinterpret_cast<void* volatile*>(&entry), stub);
				VirtualProtect(&entry, sizeof(entry), protection, &protection);
				guarded.push_back({ slot, original });
				++done;
			}
		}
		return done;
	}

	std::vector<std::string> CheckHooks()
	{
		std::scoped_lock         l{ installLock };
		std::vector<std::string> lines;
		for (const auto& g : guarded) {
			const auto name = NameOf(g.slot);
			const auto owner = ModuleAt(g.original);
			if (!owner.handle) {
				lines.push_back(std::format("{} is called through code made at runtime, outside any module (a hook's)", name));
				continue;
			}
			if (!owner.system) {
				lines.push_back(std::format("{} is called in {} (not Windows' own: it replaced our import)", name, owner.name));
				continue;
			}
			if (const auto hook = HookOf(g.original); !hook.empty()) {
				lines.push_back(std::format("{} {}", name, hook));
			}
		}
		// The crash report's copy: every line, cut to fit.
		Writer w{ hookText };
		for (const auto& line : lines) {
			w.Add("Call guard: ");
			w.Add(line);
			w.Add(".\n");
		}
		hookText[w.at] = '\0';

		std::vector<std::string> fresh;
		for (const auto& line : lines) {
			if (std::ranges::find(lastHooks, line) == lastHooks.end()) {
				fresh.push_back(line);
			}
		}
		lastHooks = std::move(lines);
		return fresh;
	}

	namespace
	{
		std::uint8_t* StubOf(std::size_t a_slot)
		{
			return const_cast<std::uint8_t*>(F4MP_CallGuardStubs) + a_slot * 16;
		}

		// Each stub begins `mov r10d, n` (41 BA n): the assembler laid them out as CallGuardThunk.asm says.
		bool StubsAsBuilt()
		{
			for (std::size_t slot = 0; slot < SLOTS; ++slot) {
				const auto stub = StubOf(slot);
				std::uint32_t n = 0;
				std::memcpy(&n, stub + 2, sizeof(n));
				if (stub[0] != 0x41 || stub[1] != 0xBA || n != slot) {
					return false;
				}
			}
			return true;
		}

		thread_local bool reporting = false;
	}
#else
	bool Ready() { return false; }
	void Disable() { state = -1; }
	void* Wrap(void* a_target, std::string_view) { return a_target; }
	std::size_t GuardImports(void*, std::string_view, std::span<const std::string_view>) { return 0; }
	std::vector<std::string> CheckHooks() { return {}; }
#endif
}

#ifdef F4MP_CALL_GUARD
extern "C"
{
	void* F4MP_CallGuardTargets[CallGuard::SLOTS] = {};

	void F4MP_CallGuardReport(std::uint64_t a_slot, std::uint64_t a_mask, const std::uint64_t* a_before, const std::uint64_t* a_after)
	{
		using namespace CallGuard;
		if (a_slot >= SLOTS) {
			return;
		}
		const auto lastError = GetLastError();
		const auto mask = static_cast<std::uint32_t>(a_mask);
		masks[a_slot].fetch_or(mask, std::memory_order_relaxed);
		const auto count = counts[a_slot].fetch_add(1, std::memory_order_relaxed) + 1;
		if (firstSeen[a_slot].load(std::memory_order_relaxed) == 0) {
			std::uint32_t expected = 0;
			firstSeen[a_slot].compare_exchange_strong(expected, seenOrder.fetch_add(1) + 1, std::memory_order_acq_rel);
		}
		// Said the first time, then at 10, 100, 1000... times; never from inside a report (the logger calls guarded
		// functions too).
		const auto sink = logSink.load();
		if (sink && !reporting && (count == 1 || count == 10 || count == 100 || count == 1000 || count == 10000)) {
			reporting = true;
			// Nothing may be thrown out of here: the thunk's caller is C (ENet) or a Windows or Steam call site that expects
			// no exception, and the registers are put back only after this returns.
			try {
				std::string what;
				for (std::uint32_t bit = 0; bit < GENERAL.size(); ++bit) {
					if (mask & (1u << bit)) {
						what += std::format("{}{} was {}, came back {}", what.empty() ? "" : "; ", GENERAL[bit], Kind(a_before[bit]), Kind(a_after[bit]));
					}
				}
				sink(true, std::format("Call guard: {} came back with {} changed ({}; {} time{}), which Windows' calling convention never allows: put back as they were. "
									   "Something loaded in the game changes what that function leaves in the registers.",
							   NameOf(a_slot), RegisterNames(mask), what.empty() ? "only xmm registers" : what, count, count == 1 ? "" : "s"));
			} catch (...) {
			}
			reporting = false;
		}
		SetLastError(lastError);
	}
}
#endif
