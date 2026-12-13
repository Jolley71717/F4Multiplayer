#include "trace/Trace.h"

#include <F4SE/Impl/PCH.h>
#include <RE/B/BSGraphics.h>
#include <RE/T/TESForm.h>

#include "trace/Probes.h"
#include "trace/Record.h"
#include "trace/Stub.h"

#include <Windows.h>
#include <TlHelp32.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <span>
#include <string>
#include <vector>

// wingdi.h defines ERROR, which collides with REX::ERROR.
#undef ERROR

namespace Trace
{
	namespace
	{
		using Probes::COUNT;
		using Probes::Kind;
		using Probes::PROBES;

		// Every patched probe's Address Library ID, spelled out for tools/addrcheck.ps1 and the engine audit, in the table's
		// order (marks have none). AddressesMatch holds the two lists together.
		constexpr std::array ADDRESSES{
			REL::ID{ 2229913 },  // +C742F0 Actor_Reset3D
			REL::ID{ 2230341 },  // +CA2550 Actor_Reset3DRun
			REL::ID{ 2231882 },  // +D02600 AIProcess::Update3dModel
			REL::ID{ 2200153 },  // +4C18D0 ReleaseList_4C18D0
			REL::ID{ 2229181 },  // +C45150 TaskQueue_Drain
			REL::ID{ 2227626 },  // +BD7240 JobList_MainStep
			REL::ID{ 2268879 },  // +16884A0 JobList_Wait
			REL::ID{ 1455516 },  // +25683B0 Actor's vtable (slot 0xCF: Actor::Update)
			REL::ID{ 2229759 },  // +C66910 Actor_MoveStep
			REL::ID{ 2230460 },  // +CAB070 Actor::ApplyMovementDelta
			REL::ID{ 2229706 },  // +C60B50 Actor::SetPosition
			REL::ID{ 2230399 },  // +CA5F90 Actor_Swim
			REL::ID{ 2230557 },  // +CB3560 Actor_Subgraph_CB3560
			REL::ID{ 2230558 },  // +CB37A0 Actor_WeaponSubgraph_CB37A0
			REL::ID{ 2207743 },  // +66B550 TESQuest::SetStage
			REL::ID{ 2207732 },  // +66ACE0 TESQuest::SetCompleted
			REL::ID{ 2207701 },  // +668260 QuestEvent_668260
			REL::ID{ 2195107 },  // +3903E0 Workshop::Budget::AddObject
			REL::ID{ 2195108 },  // +3905A0 Workshop::Budget::RemoveObject
			REL::ID{ 2193273 },  // +319310, its call of Actor_GetLevel at offset 0x8B
			REL::ID{ 2193259 },  // +317630 TESLeveledList::CalculateCurrentFormList, its call of Actor_GetLevel at offset 0x330
			REL::ID{ 2228915 },  // +C336B0 Pump_C336B0
			REL::ID{ 2228916 },  // +C33950 Pump_C33950
			REL::ID{ 2228984 },  // +C3A010 Pump_C3A010
			REL::ID{ 2228998 },  // +C3B030 Pump_C3B030
			REL::ID{ 2229119 },  // +C42470 Pump_C42470
		};

		consteval bool AddressesMatch()
		{
			std::size_t next = 0;
			for (const auto& probe : PROBES) {
				if (probe.kind == Kind::kMark) {
					continue;
				}
				if (next >= ADDRESSES.size() || ADDRESSES[next].id() != probe.id) {
					return false;
				}
				++next;
			}
			return next == ADDRESSES.size();
		}
		static_assert(AddressesMatch(), "EngineTrace: ADDRESSES and Probes::PROBES name different IDs");

		constexpr std::size_t MEMORY = 64 * 1024;  // the stubs' memory: room for over 300, one allocation granule
		constexpr auto        STATUS_EVERY = std::chrono::seconds(10);
		constexpr int         PATCH_TRIES = 50;   // a thread caught inside a prologue moves on within a millisecond or two
		constexpr auto        CSV_NAME = "F4Multiplayer_enginetrace.csv";

		Host*                                      host = nullptr;  // main thread
		Recorder                                   recorder;
		std::atomic<std::uint32_t>                 mainThread{ 0 };
		std::atomic<const volatile std::uint32_t*> frameCount{ nullptr };

		struct State
		{
			bool           in = false;  // patched (a mark: always)
			std::string    refused;     // why it can't be, once asked
			std::uintptr_t stub = 0;    // its stub, once written
		};
		std::array<State, COUNT> states{};  // main thread

		std::uintptr_t memory = 0;
		std::size_t    memoryUsed = 0;

		std::chrono::steady_clock::time_point nextStatus{};

		std::uint32_t Frame32()
		{
			const auto at = frameCount.load(std::memory_order_relaxed);
			return at ? *at : 0;
		}

		// A TESForm*'s form ID, 0 for null. Under __try: the stub's frame has no unwind data, so a fault here must stop here.
		std::uint32_t FormIdAt(std::uint64_t a_form)
		{
			if (a_form < 0x10000) {
				return 0;
			}
			__try {
				return reinterpret_cast<const RE::TESForm*>(a_form)->GetFormID();
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return 0;
			}
		}

		std::uint32_t Pick(Probes::Arg a_arg, std::uint64_t a_rcx, std::uint64_t a_rdx, std::uint64_t a_r8)
		{
			std::uint64_t value = 0;
			switch (a_arg.from) {
			case Probes::From::kNone:
				return 0;
			case Probes::From::kRcx:
				value = a_rcx;
				break;
			case Probes::From::kRdx:
				value = a_rdx;
				break;
			case Probes::From::kR8:
				value = a_r8;
				break;
			}
			return a_arg.as == Probes::As::kForm ? FormIdAt(value) : static_cast<std::uint32_t>(value);
		}

		// What every stub calls (Stub.h), on whatever thread the engine ran the probed code. No lock, no allocation.
		void Record(std::uint32_t a_probe, std::uint64_t a_rcx, std::uint64_t a_rdx, std::uint64_t a_r8)
		{
			if (a_probe >= COUNT || !recorder.Selected(a_probe)) {
				return;
			}
			const auto& probe = PROBES[a_probe];
			const auto  thread = static_cast<std::uint32_t>(GetCurrentThreadId());
			recorder.Record(a_probe, Frame32(), thread, thread == mainThread.load(std::memory_order_relaxed), Pick(probe.tag, a_rcx, a_rdx, a_r8),
				Pick(probe.extra, a_rcx, a_rdx, a_r8));
		}

		std::uintptr_t ImageBase()
		{
			return reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
		}

		// Whether a_address is in this plugin's own image (a slot already pointing at one of our hooks: Puppets').
		bool OursAt(std::uintptr_t a_address)
		{
			HMODULE module = nullptr;
			if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&Record), &module)) {
				return false;
			}
			const auto base = reinterpret_cast<std::uintptr_t>(module);
			const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
			const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
			return a_address >= base && a_address < base + nt->OptionalHeader.SizeOfImage;
		}

		// One place to write, and how far past it no thread may be stopped (an entry's moved instructions after the first).
		struct Patch
		{
			std::size_t                 probe = 0;
			std::uintptr_t              at = 0;
			std::array<std::uint8_t, 8> bytes{};
			std::size_t                 size = 0;
			std::size_t                 guard = 0;
		};

		enum class Applied
		{
			kDone,
			kBusy,    // a thread stood inside a moved prologue: try again
			kFailed,  // a page could not be made writable
		};

		// Every patch at once, with every other thread of the game stopped: a thread may be running the very code. One
		// stopped after the first of two moved instructions would come back to the middle of our jump, so a thread inside
		// a guard leaves everything as it was (kBusy). Between SuspendThread and ResumeThread there are only system calls
		// and copies into memory made before: a stopped thread may hold the heap's lock or the log's.
		Applied Apply(std::span<const Patch> a_patches)
		{
			std::vector<DWORD> protections(a_patches.size(), 0);
			for (std::size_t i = 0; i < a_patches.size(); ++i) {
				if (!VirtualProtect(reinterpret_cast<void*>(a_patches[i].at), a_patches[i].size, PAGE_EXECUTE_READWRITE, &protections[i])) {
					for (std::size_t j = i; j-- > 0;) {
						DWORD was = 0;
						VirtualProtect(reinterpret_cast<void*>(a_patches[j].at), a_patches[j].size, protections[j], &was);
					}
					return Applied::kFailed;
				}
			}

			std::vector<DWORD> ids;
			ids.reserve(1024);
			if (const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); snapshot != INVALID_HANDLE_VALUE) {
				const auto    process = GetCurrentProcessId();
				THREADENTRY32 entry{};
				entry.dwSize = sizeof(entry);
				for (auto more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry)) {
					if (entry.th32OwnerProcessID == process) {
						ids.push_back(entry.th32ThreadID);
					}
				}
				CloseHandle(snapshot);
			}
			std::vector<HANDLE> stopped;
			stopped.reserve(ids.size());

			const auto self = GetCurrentThreadId();
			bool       busy = false;
			for (const auto id : ids) {
				if (id == self) {
					continue;
				}
				const auto thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, id);
				if (!thread) {
					continue;  // ended since the snapshot
				}
				if (SuspendThread(thread) == static_cast<DWORD>(-1)) {
					CloseHandle(thread);
					continue;
				}
				stopped.push_back(thread);
				CONTEXT context{};
				context.ContextFlags = CONTEXT_CONTROL;
				if (!GetThreadContext(thread, &context)) {  // also waits until the thread has stopped
					busy = true;
					break;
				}
				for (const auto& patch : a_patches) {
					if (patch.guard != 0 && context.Rip > patch.at && context.Rip < patch.at + patch.guard) {
						busy = true;
					}
				}
				if (busy) {
					break;
				}
			}
			if (!busy) {
				for (const auto& patch : a_patches) {
					std::memcpy(reinterpret_cast<void*>(patch.at), patch.bytes.data(), patch.size);
					FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(patch.at), patch.size);
				}
			}
			for (const auto thread : stopped) {
				ResumeThread(thread);
				CloseHandle(thread);
			}
			for (std::size_t j = a_patches.size(); j-- > 0;) {
				DWORD was = 0;
				VirtualProtect(reinterpret_cast<void*>(a_patches[j].at), a_patches[j].size, protections[j], &was);
			}
			return busy ? Applied::kBusy : Applied::kDone;
		}

		std::string Hex(std::span<const std::uint8_t> a_bytes)
		{
			std::string out;
			for (const auto b : a_bytes) {
				out += std::format("{}{:02X}", out.empty() ? "" : " ", b);
			}
			return out;
		}

		// Probe a_i's stub written and its patch made ready; or why not (1.11.240's bytes not there, no room, out of reach).
		std::string Prepare(std::size_t a_i, Patch& a_patch)
		{
			const auto& probe = PROBES[a_i];
			const auto  image = ImageBase();
			const REL::ID id{ probe.id };
			if (static_cast<std::uint32_t>(id.offset()) != (probe.kind == Kind::kCall ? probe.rva - probe.at : probe.rva)) {
				return std::format("the Address Library puts ID {} at +{:X}, not where 1.11.240 has it", probe.id, id.offset());
			}
			const auto base = id.address();
			std::uintptr_t next = 0;
			std::span<const std::uint8_t> moved;
			Stub::Place place;
			switch (probe.kind) {
			case Kind::kEntry:
				{
					moved = { probe.moved.data(), probe.movedSize };
					if (std::memcmp(reinterpret_cast<const void*>(base), moved.data(), moved.size()) != 0) {
						return std::format("it begins {}, not as 1.11.240 has it (another plugin's hook?)", Hex({ reinterpret_cast<const std::uint8_t*>(base), moved.size() }));
					}
					next = base + moved.size();
					place.movedFrom = base;
					place.ripDisp = probe.ripDisp;
					a_patch.at = base;
					a_patch.guard = moved.size();
					break;
				}
			case Kind::kCall:
				{
					const auto                  site = base + probe.at;
					std::array<std::uint8_t, 5> bytes{};
					std::memcpy(bytes.data(), reinterpret_cast<const void*>(site), bytes.size());
					const auto target = Stub::CallTarget(bytes, site);
					if (!target || *target != image + probe.target) {
						return std::format("+{:X} holds {}, not 1.11.240's call of +{:X} (another plugin's hook?)", probe.rva, Hex(bytes), probe.target);
					}
					next = *target;
					a_patch.at = site;
					break;
				}
			case Kind::kSlot:
				{
					const auto slot = base + sizeof(void*) * probe.at;
					const auto current = *reinterpret_cast<const std::uintptr_t*>(slot);
					if (current != image + probe.target && !OursAt(current)) {
						return std::format("slot 0x{:X} holds +{:X}, not 1.11.240's +{:X} nor one of our hooks (another plugin's hook?)", probe.at, current - image, probe.target);
					}
					next = current;
					a_patch.at = slot;
					break;
				}
			case Kind::kMark:
				return {};
			}

			auto& state = states[a_i];
			if (state.stub == 0) {
				if (memoryUsed + Stub::SIZE > MEMORY) {
					return std::format("no room for its stub ({} of {} bytes used)", memoryUsed, MEMORY);
				}
				state.stub = memory + memoryUsed;
				memoryUsed += Stub::SIZE;
			}
			place.stub = state.stub;
			const auto code = Stub::Build(static_cast<std::uint32_t>(a_i), reinterpret_cast<std::uintptr_t>(&recorder.on), reinterpret_cast<std::uintptr_t>(&Record),
				moved, next, place);
			if (!code) {
				return "its stub can't be built here (a moved read out of reach)";
			}
			std::memcpy(reinterpret_cast<void*>(state.stub), code->bytes.data(), code->size);
			FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(state.stub), code->size);

			a_patch.probe = a_i;
			if (probe.kind == Kind::kSlot) {
				std::memcpy(a_patch.bytes.data(), &state.stub, sizeof(state.stub));
				a_patch.size = sizeof(state.stub);
				return {};
			}
			const auto branch = probe.kind == Kind::kEntry ? Stub::Jump(a_patch.at, state.stub) : Stub::CallTo(a_patch.at, state.stub);
			if (!branch) {
				return "the stub is out of a jump's reach";
			}
			std::memcpy(a_patch.bytes.data(), branch->data(), branch->size());
			a_patch.size = branch->size();
			return {};
		}

		// The probes not in yet, put in: each checked, then all patched at once. What was done, for the reply.
		std::string Put(std::span<const std::size_t> a_probes)
		{
			if (frameCount.load() == nullptr) {
				if (const auto graphics = RE::BSGraphics::State::GetSingleton()) {
					frameCount = &graphics->frameCount;
				}
			}
			if (memory == 0) {
				memory = host->StubMemory(MEMORY);
				if (memory == 0) {
					host->Warn("EngineTrace: no memory near the game's code for the probes' stubs; nothing put in");
					return "no memory for stubs";
				}
			}
			recorder.MakeRing();

			std::vector<Patch> patches;
			std::size_t        refused = 0;
			for (const auto i : a_probes) {
				auto& state = states[i];
				if (state.in) {
					continue;
				}
				if (PROBES[i].kind == Kind::kMark) {
					state.in = true;
					continue;
				}
				Patch patch;
				if (auto why = Prepare(i, patch); !why.empty()) {
					state.refused = std::move(why);
					++refused;
					host->Warn(std::format("EngineTrace: {} refused: {}", PROBES[i].name, state.refused));
					continue;
				}
				patches.push_back(patch);
			}
			if (patches.empty()) {
				return std::format("patched=0 refused={}", refused);
			}
			auto applied = Applied::kBusy;
			int  tries = 0;
			while (tries++ < PATCH_TRIES && (applied = Apply(patches)) == Applied::kBusy) {
				Sleep(1);
			}
			for (const auto& patch : patches) {
				auto&       state = states[patch.probe];
				const auto& probe = PROBES[patch.probe];
				if (applied == Applied::kDone) {
					state.in = true;
					state.refused.clear();
					host->Info(std::format("EngineTrace: {} put in ({} at +{:X}{})", probe.name, Probes::KindName(probe.kind), probe.rva,
						probe.kind == Kind::kEntry ? std::format(", {} bytes moved", probe.movedSize) : probe.kind == Kind::kSlot ? std::format(", slot 0x{:X}", probe.at) : std::string{}));
				} else {
					state.refused = applied == Applied::kBusy ? std::format("a thread stayed inside its first instructions through {} tries", PATCH_TRIES) : "its page could not be made writable";
					++refused;
					host->Warn(std::format("EngineTrace: {} refused: {}", probe.name, state.refused));
				}
			}
			return std::format("patched={} refused={} tries={}", applied == Applied::kDone ? patches.size() : 0, refused, tries);
		}

		std::string StateOf(std::size_t a_i)
		{
			const auto& state = states[a_i];
			if (!state.refused.empty() && !state.in) {
				return "refused";
			}
			if (!state.in) {
				return "off";
			}
			return recorder.Selected(a_i) ? "on" : "idle";
		}

		std::string Status()
		{
			std::size_t in = 0, selected = 0, refused = 0;
			for (std::size_t i = 0; i < COUNT; ++i) {
				in += states[i].in;
				selected += states[i].in && recorder.Selected(i);
				refused += !states[i].in && !states[i].refused.empty();
			}
			const auto ring = recorder.GetRing();
			return std::format("enginetrace={} selected={} in={} refused={} of={} filter={} ring={}/{} dropped={} frame={}", recorder.on.load() ? "on" : "off", selected, in, refused, COUNT,
				recorder.filter.Describe(), ring ? ring->Written() - ring->Dropped() : 0, ring ? ring->Capacity() : 0, ring ? ring->Dropped() : 0, Frame32());
		}

		std::string Dump()
		{
			const auto rows = recorder.Rows();
			const auto byProbe = RowsByProbe(rows);
			host->Info(std::format("EngineTrace: dump at frame {}: {}", Frame32(), Status()));
			for (std::size_t i = 0; i < COUNT; ++i) {
				host->Info(Line(PROBES[i].name, StateOf(i), recorder.Read(i), byProbe[i]));
			}
			std::vector<std::string> lines;
			lines.reserve(rows.size() + 1);
			lines.emplace_back(CSV_HEADER);
			for (const auto& row : rows) {
				lines.push_back(CsvRow(row));
			}
			const bool written = host->WriteRows(CSV_NAME, lines);
			host->Info(written ? std::format("EngineTrace: {} ring rows written to {}", rows.size(), CSV_NAME) : std::format("EngineTrace: {} could not be written", CSV_NAME));
			host->Flush();
			return written ? std::format("dumped {} probes, {} ring rows -> {}", COUNT, rows.size(), CSV_NAME)
			               : std::format("dumped {} probes; the ring's {} rows not written ({} could not be opened)", COUNT, rows.size(), CSV_NAME);
		}

		std::vector<std::string_view> Words(std::string_view a_args)
		{
			std::vector<std::string_view> out;
			while (!a_args.empty()) {
				const auto start = a_args.find_first_not_of(' ');
				if (start == std::string_view::npos) {
					break;
				}
				a_args.remove_prefix(start);
				const auto end = a_args.find(' ');
				out.push_back(a_args.substr(0, end));
				a_args.remove_prefix(end == std::string_view::npos ? a_args.size() : end);
			}
			return out;
		}

		std::optional<std::vector<std::size_t>> ProbeList(std::string_view a_text, std::string& a_error)
		{
			std::string bad;
			auto        list = ParseProbes(a_text, &bad);
			if (!list) {
				a_error = bad.empty() ? "error: no probe named" : std::format("error: no probe {} (enginetrace list)", bad);
			}
			return list;
		}

		std::uint16_t Index(std::string_view a_name, std::string& a_error)
		{
			const auto i = Probes::Find(a_name);
			if (i == COUNT && a_error.empty()) {
				a_error = std::format("error: no probe {} (enginetrace list)", a_name);
			}
			return static_cast<std::uint16_t>(i);
		}

		std::string On(std::string_view a_list)
		{
			std::string error;
			const auto  list = ProbeList(a_list.empty() ? std::string_view{ "all" } : a_list, error);
			if (!list) {
				return error;
			}
			const auto put = Put(*list);
			for (const auto i : *list) {
				recorder.Select(i, states[i].in);
			}
			recorder.on.store(1);
			nextStatus = std::chrono::steady_clock::now() + STATUS_EVERY;
			host->Info(std::format("EngineTrace: recording ({}; {})", put, Status()));
			return std::format("{} {}", put, Status());
		}

		constexpr std::string_view USAGE =
			"error: usage: enginetrace [status] | on [probe,...|all] | off | dump | clear | list | only <formid>|players|all | ring <probe,...|all|default|none> | "
			"order <a> <b> [same] | between <a> <b> <probe,...>";
	}

	void Init(Host& a_host, std::uint32_t a_mainThread)
	{
		host = &a_host;
		mainThread = a_mainThread;
	}

	void Tick()
	{
		if (recorder.on.load(std::memory_order_relaxed) == 0 || !host) {
			return;
		}
		const auto now = std::chrono::steady_clock::now();
		if (now < nextStatus) {
			return;
		}
		nextStatus = now + STATUS_EVERY;
		std::string calls;
		for (std::size_t i = 0; i < COUNT; ++i) {
			if (states[i].in && recorder.Selected(i)) {
				calls += std::format(" {}={}", PROBES[i].name, recorder.Read(i).calls);
			}
		}
		host->Info(std::format("EngineTrace: on at frame {}, filter {}, calls:{}", Frame32(), recorder.filter.Describe(), calls));
	}

	bool WantsPlayers()
	{
		return recorder.on.load(std::memory_order_relaxed) != 0 && recorder.filter.PlayersOn();
	}

	void SetPlayers(std::span<const std::uint32_t> a_formIds)
	{
		recorder.filter.SetPlayers(a_formIds);
	}

	void Mark(MarkId a_mark, std::uint32_t a_tag, std::uint32_t a_extra)
	{
		if (recorder.on.load(std::memory_order_relaxed) == 0) {
			return;
		}
		const auto probe = Probes::FindMark(static_cast<std::uint32_t>(a_mark));
		const auto thread = static_cast<std::uint32_t>(GetCurrentThreadId());
		recorder.Record(probe, Frame32(), thread, thread == mainThread.load(std::memory_order_relaxed), a_tag, a_extra);
	}

	void OnMessage(std::uint32_t a_type, const void* a_data, std::uint32_t a_length)
	{
		if (const auto message = ReadMark(a_type, a_data, a_length)) {
			Mark(static_cast<MarkId>(message->mark), message->tag, message->extra);
		}
	}

	std::string Command(std::string_view a_args)
	{
		if (!host) {
			return "error: the trace has no host (Trace::Init)";
		}
		const auto words = Words(a_args);
		const auto verb = words.empty() ? std::string_view{ "status" } : words[0];
		if (verb == "status" && words.size() <= 1) {
			return Status();
		}
		if (verb == "on" && words.size() <= 2) {
			return On(words.size() == 2 ? words[1] : std::string_view{});
		}
		if (verb == "off" && words.size() == 1) {
			recorder.on.store(0);
			if (host) {
				host->Info(std::format("EngineTrace: recording off ({})", Status()));
			}
			return Status();
		}
		if (verb == "dump" && words.size() == 1) {
			return Dump();
		}
		if (verb == "clear" && words.size() == 1) {
			recorder.Clear();
			return Status();
		}
		if (verb == "list" && words.size() == 1) {
			std::string out;
			for (std::size_t i = 0; i < COUNT; ++i) {
				const auto& p = PROBES[i];
				out += std::format("{}{} {} +{:X} {}{}", out.empty() ? "" : "; ", p.name, Probes::KindName(p.kind), p.rva, StateOf(i), recorder.Ordered(i) ? " ordered" : "");
			}
			return out;
		}
		if (verb == "only" && words.size() == 2) {
			if (words[1] == "all") {
				recorder.filter.All();
			} else if (words[1] == "players") {
				recorder.filter.Players();
			} else if (const auto id = ParseFormId(words[1])) {
				recorder.filter.Only(*id);
			} else {
				return "error: usage: enginetrace only <formid>|players|all";
			}
			return Status();
		}
		if (verb == "ring" && words.size() == 2) {
			if (words[1] == "default" || words[1] == "none") {
				for (std::size_t i = 0; i < COUNT; ++i) {
					recorder.Order(i, words[1] == "default" && PROBES[i].ordered);
				}
			} else {
				std::string error;
				const auto  list = ProbeList(words[1], error);
				if (!list) {
					return error;
				}
				for (const auto i : *list) {
					recorder.Order(i, true);
				}
			}
			return Status();
		}
		if (verb == "order" && (words.size() == 3 || (words.size() == 4 && words[3] == "same"))) {
			std::string error;
			const auto  a = Index(words[1], error);
			const auto  b = Index(words[2], error);
			if (!error.empty()) {
				return error;
			}
			const auto rows = recorder.Rows();
			const bool same = words.size() == 4;
			return Trace::Describe(Order(rows, a, b, same), words[1], words[2], same);
		}
		if (verb == "between" && words.size() == 4) {
			std::string error;
			const auto  a = Index(words[1], error);
			const auto  b = Index(words[2], error);
			const auto  inside = ProbeList(words[3], error);
			if (!error.empty() || !inside) {
				return error;
			}
			const auto rows = recorder.Rows();
			return Trace::Describe(Inside(rows, a, b, *inside), words[1], words[2]);
		}
		return std::string{ USAGE };
	}
}
