#include "trace/Trace.h"

#include <F4SE/Impl/PCH.h>
#include <RE/B/BSGraphics.h>
#include <RE/T/TESForm.h>

#include "Runtime.h"
#include "trace/Probes.h"
#include "trace/Record.h"
#include "trace/Stub.h"

#include <Windows.h>
#include <winternl.h>

#include <intrin.h>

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
			REL::ID{ 2227616 },  // +BD6CE0, 0x60 past it the thunk +BD6D40, +BD7240's one way in: JobList_MainStep (wrapped; the serving thread's)
			REL::ID{ 2268879 },  // +16884A0 JobList_Wait
			REL::ID{ 1455516 },  // +25683B0 Actor's vtable (slot 0xCF: Actor::Update)
			REL::ID{ 2229759 },  // +C66910 Actor_MoveStep
			REL::ID{ 2230460 },  // +CAB070 Actor::ApplyMovementDelta
			REL::ID{ 2229706 },  // +C60B50 Actor::SetPosition
			REL::ID{ 2201138 },  // +513DB0 TESObjectREFR_SetLocationOnReference
			REL::ID{ 2230399 },  // +CA5F90 Actor_Swim
			REL::ID{ 2315168 },  // +211D030 VM_DispatchMethodCall (IVirtualMachine slot 0x2D)
			REL::ID{ 2230557 },  // +CB3560 Actor_Subgraph_CB3560
			REL::ID{ 2230558 },  // +CB37A0 Actor_WeaponSubgraph_CB37A0
			REL::ID{ 2231177 },  // +CD6C60 Actor_PerformAction
			REL::ID{ 2235378 },  // +E00360 LoopingActivate_Handle
			REL::ID{ 2235379 },  // +E00390 ReevaluateGraphStateHandler, slot 1: Anim_ReevaluateGraphState
			REL::ID{ 2207743 },  // +66B550 TESQuest::SetStage
			REL::ID{ 2207732 },  // +66ACE0 TESQuest::SetCompleted
			REL::ID{ 2190115 },  // +27AC00 ExtraDataList_SetOwner
			REL::ID{ 2207701 },  // +668260 QuestEvent_668260
			REL::ID{ 2208861 },  // +6BFCE0 Sky::ForceWeather
			REL::ID{ 2208859 },  // +6BFB60 Sky::SetWeather
			REL::ID{ 2233969 },  // +DA6DD0 Regions_Pick_DA6DD0
			REL::ID{ 2200787 },  // +4FAAE0 TESObjectREFR_SetDelete (TESForm slot 0x28)
			REL::ID{ 2195107 },  // +3903E0 Workshop::Budget::AddObject
			REL::ID{ 2195108 },  // +3905A0 Workshop::Budget::RemoveObject
			REL::ID{ 2248538 },  // +1036880 Console_RunQueuedCommands
			REL::ID{ 2204287 },  // +5B2690 Script_CompileAndRun
			REL::ID{ 2229669 },  // +C5D360 Actor::SetGhost
			REL::ID{ 2230113 },  // +C8F9F0 Actor::AddToFaction
			REL::ID{ 2230115 },  // +C8FB70 Actor::RemoveFromFaction
			REL::ID{ 2230339 },  // +CA00C0 Actor::KillImpl
			REL::ID{ 2229621 },  // +C5B2B0 Actor::CalculateEssentialProtected
			REL::ID{ 2231392 },  // +CE5E20 ActorEquipManager::EquipObject
			REL::ID{ 2193273 },  // +319310, its call of Actor_GetLevel at offset 0x8B
			REL::ID{ 2193259 },  // +317630 TESLeveledList::CalculateCurrentFormList, its call of Actor_GetLevel at offset 0x330
			REL::ID{ 2200949 },  // +502C70 TESObjectREFR::AddInventoryItem
			REL::ID{ 2228915 },  // +C336B0 Pump_C336B0
			REL::ID{ 2228916 },  // +C33950 Pump_C33950
			REL::ID{ 2228984 },  // +C3A010 Pump_C3A010
			REL::ID{ 2228998 },  // +C3B030 Pump_C3B030
			REL::ID{ 2229119 },  // +C42470 Pump_C42470
			REL::ID{ 2200919 },  // +500BA0 TESObjectREFR::RemoveItem
			REL::ID{ 2189244 },  // +2550F0 BGSMod::Template::Items::CreateInstanceDataForObjectAndExtra
			REL::ID{ 2227557 },  // +BD5760 TESAnim_Queue
			REL::ID{ 2200155 },  // +4C1A30 WalkJob_4C1A30
			REL::ID{ 2229661 },  // +C5D0D0 Actor_Disable
			REL::ID{ 2201151 },  // +515FC0 REFR_DisableRun
			REL::ID{ 2229568 },  // +C58D50 Actor::Set3D, its call of +CE06C0 at offset 0x231: Actor_Drop3D
			REL::ID{ 2195155 },  // +398CB0 Workshop::PlaceCurrentReference
			REL::ID{ 2195152 },  // +397780 Workshop_PutDown (no name of its own; SharedMove.h: UpdateActiveEdit's second half)
			REL::ID{ 2195055 },  // +38C3B0 Workshop::MakeReferenceStatic
			REL::ID{ 2195125 },  // +393F30 Workshop::ScrapReference
			REL::ID{ 2195122 },  // +393220 Workshop::DestroyItem
			REL::ID{ 2195123 },  // +393660 Workshop_FinishDestroyItem
			REL::ID{ 2233152 },  // +D733A0 PlayerCharacter_GiveCommand
			REL::ID{ 2201591 },  // +52C310 SendCommandModeGiveCommand
			REL::ID{ 2204588 },  // +5C8770 Console_ShowMap
			REL::ID{ 2278217 },  // +1897140 CharController_SetSupportBody
		};

		consteval bool AddressesMatch()
		{
			std::size_t next = 0;
			for (const auto& probe : PROBES) {
				if (probe.kind == Kind::kMark) {
					continue;
				}
				if (next >= ADDRESSES.size() || Runtime::OwnNumber(ADDRESSES[next]) != probe.id) {
					return false;
				}
				++next;
			}
			return next == ADDRESSES.size();
		}
		static_assert(AddressesMatch(), "EngineTrace: ADDRESSES and Probes::PROBES name different IDs");

		constexpr std::size_t MEMORY = 64 * 1024;  // the stubs' memory: one allocation granule, room for 255 stubs
		// Its first bytes: the unwind data every stub's RUNTIME_FUNCTIONs point at (Stub::SAVE_UNWIND, Stub::WRAP_UNWIND).
		constexpr std::size_t SAVE_UNWIND_AT = 0;
		constexpr std::size_t WRAP_UNWIND_AT = 32;
		constexpr std::size_t HEADER = 64;
		static_assert(Stub::SAVE_UNWIND.size() <= WRAP_UNWIND_AT && WRAP_UNWIND_AT + Stub::WRAP_UNWIND.size() <= HEADER);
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
			bool           unwound = false;  // its stub's RUNTIME_FUNCTIONs given to the system (RtlAddFunctionTable)
		};
		std::array<State, COUNT> states{};  // main thread
		// Each stub's ranges with unwind data: its save, and a wrap's frame (RtlAddFunctionTable keeps a pointer: they stay).
		std::array<RUNTIME_FUNCTION, 2 * COUNT> functions{};

		std::uintptr_t memory = 0;
		std::size_t    memoryUsed = 0;

		std::chrono::steady_clock::time_point nextStatus{};

		std::uint32_t Frame32()
		{
			const auto at = frameCount.load(std::memory_order_relaxed);
			return at ? *at : 0;
		}

		// A TESForm*'s form ID, 0 for null. Under __try: a stale pointer in an argument register faults here and stops here.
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

		// The form a pointer to a TESForm* names (a BGSObjectInstance's object), 0 for null. Under __try, as FormIdAt.
		std::uint32_t FormIdThrough(std::uint64_t a_at)
		{
			if (a_at < 0x10000) {
				return 0;
			}
			std::uint64_t form = 0;
			__try {
				form = *reinterpret_cast<const std::uint64_t*>(a_at);
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return 0;
			}
			return FormIdAt(form);
		}

		std::uint32_t Pick(Probes::Arg a_arg, std::uint64_t a_rcx, std::uint64_t a_rdx, std::uint64_t a_r8, std::uint32_t a_caller)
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
			case Probes::From::kCaller:
				return a_caller;
			}
			switch (a_arg.as) {
			case Probes::As::kForm:
				return FormIdAt(value);
			case Probes::As::kFormAt:
				return FormIdThrough(value);
			default:
				return static_cast<std::uint32_t>(value);
			}
		}

		// The game's image, set before a stub is written (Record runs on any thread).
		std::uintptr_t imageBegin = 0;
		std::uintptr_t imageEnd = 0;

		// What every stub calls (Stub.h), on whatever thread the engine ran the probed code. No lock, no allocation. A wrap's
		// stub calls it again as the function returns, with Stub::EXIT in a_probe: that row's extra is 1 (0 as it entered).
		void Record(std::uint32_t a_probe, std::uint64_t a_rcx, std::uint64_t a_rdx, std::uint64_t a_r8)
		{
			const bool returned = (a_probe & Stub::EXIT) != 0;
			const auto i = a_probe & ~Stub::EXIT;
			if (i >= COUNT || !recorder.Selected(i)) {
				return;
			}
			const auto& probe = PROBES[i];
			std::uint32_t caller = 0;
			if (!returned && probe.kind != Kind::kWrap && (probe.tag.from == Probes::From::kCaller || probe.extra.from == Probes::From::kCaller)) {
				caller = Stub::CallerRva(static_cast<const std::uint64_t*>(_AddressOfReturnAddress())[Stub::CALLER_SLOT], imageBegin, imageEnd);
			}
			const auto  thread = static_cast<std::uint32_t>(GetCurrentThreadId());
			const auto  tag = returned ? 0 : Pick(probe.tag, a_rcx, a_rdx, a_r8, caller);
			const auto  extra = probe.kind == Kind::kWrap ? (returned ? 1u : 0u) : Pick(probe.extra, a_rcx, a_rdx, a_r8, caller);
			recorder.Record(i, Frame32(), thread, thread == mainThread.load(std::memory_order_relaxed), tag, extra);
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
			kBusy,    // a thread stood inside a moved prologue, or one could not be stopped: try again
			kFailed,  // a page could not be made writable, or the game's threads could not be listed
		};

		struct Outcome
		{
			Applied     applied = Applied::kFailed;
			std::size_t busyPatch = SIZE_MAX;  // kBusy: the patch a thread stood in (SIZE_MAX: a thread not stopped, or a new one)
		};

		// The game's threads, listed by the kernel into memory of our own (NtQuerySystemInformation): no allocation, no
		// lock, so it may run while threads are stopped. a_ids must have its capacity already. False if it doesn't fit.
		using QuerySystem = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
		constexpr ULONG SYSTEM_PROCESS_INFORMATION_CLASS = 5;
		static_assert(sizeof(SYSTEM_PROCESS_INFORMATION) == 0x100 && sizeof(SYSTEM_THREAD_INFORMATION) == 0x50);

		bool ListThreads(QuerySystem a_query, std::span<std::byte> a_buffer, std::vector<DWORD>& a_ids)
		{
			a_ids.clear();
			ULONG needed = 0;
			if (!a_query || a_query(SYSTEM_PROCESS_INFORMATION_CLASS, a_buffer.data(), static_cast<ULONG>(a_buffer.size()), &needed) < 0) {
				return false;
			}
			const auto process = GetCurrentProcessId();
			std::size_t offset = 0;
			for (;;) {
				const auto p = reinterpret_cast<const SYSTEM_PROCESS_INFORMATION*>(a_buffer.data() + offset);
				if (static_cast<DWORD>(reinterpret_cast<std::uintptr_t>(p->UniqueProcessId)) == process) {
					const auto threads = reinterpret_cast<const SYSTEM_THREAD_INFORMATION*>(p + 1);
					for (ULONG t = 0; t < p->NumberOfThreads; ++t) {
						if (a_ids.size() == a_ids.capacity()) {
							return false;
						}
						a_ids.push_back(static_cast<DWORD>(reinterpret_cast<std::uintptr_t>(threads[t].ClientId.UniqueThread)));
					}
					return true;
				}
				if (p->NextEntryOffset == 0) {
					return false;
				}
				offset += p->NextEntryOffset;
			}
		}

		// Every patch at once, with every other thread of the game stopped: a thread may be running the very code. One
		// stopped after the first of two moved instructions would come back to the middle of our jump, so a thread inside
		// a guard leaves everything as it was (kBusy, naming the patch). So does a thread that can't be stopped, and one
		// started after the list was made (the threads are listed again once all are stopped). Between SuspendThread and
		// ResumeThread there are only system calls and copies into memory made before: a stopped thread may hold the
		// heap's lock or the log's.
		Outcome Apply(std::span<const Patch> a_patches)
		{
			static const auto query = reinterpret_cast<QuerySystem>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation"));
			static std::vector<std::byte> buffer(std::size_t{ 4 } << 20);  // every process's threads: a few hundred KB
			std::vector<DWORD>  ids, again;
			std::vector<HANDLE> stopped;
			ids.reserve(4096);
			again.reserve(4096);
			stopped.reserve(4096);
			if (!ListThreads(query, buffer, ids)) {
				return { Applied::kFailed };
			}

			std::vector<DWORD> protections(a_patches.size(), 0);
			for (std::size_t i = 0; i < a_patches.size(); ++i) {
				if (!VirtualProtect(reinterpret_cast<void*>(a_patches[i].at), a_patches[i].size, PAGE_EXECUTE_READWRITE, &protections[i])) {
					for (std::size_t j = i; j-- > 0;) {
						DWORD was = 0;
						VirtualProtect(reinterpret_cast<void*>(a_patches[j].at), a_patches[j].size, protections[j], &was);
					}
					return { Applied::kFailed };
				}
			}

			const auto self = GetCurrentThreadId();
			Outcome    out{ Applied::kDone };
			std::vector<DWORD> held;  // the ids stopped, in step with `stopped`
			held.reserve(4096);
			for (const auto id : ids) {
				if (id == self) {
					continue;
				}
				const auto thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, id);
				if (!thread) {
					continue;  // ended since the list: the second list says if it is still there
				}
				if (SuspendThread(thread) == static_cast<DWORD>(-1)) {
					CloseHandle(thread);
					continue;  // likewise
				}
				stopped.push_back(thread);
				held.push_back(id);
				CONTEXT context{};
				context.ContextFlags = CONTEXT_CONTROL;
				if (!GetThreadContext(thread, &context)) {  // also waits until the thread has stopped
					out = { Applied::kBusy };
					break;
				}
				for (std::size_t p = 0; p < a_patches.size(); ++p) {
					const auto& patch = a_patches[p];
					if (patch.guard != 0 && context.Rip > patch.at && context.Rip < patch.at + patch.guard) {
						out = { Applied::kBusy, p };
					}
				}
				if (out.applied != Applied::kDone) {
					break;
				}
			}
			if (out.applied == Applied::kDone) {
				// A thread made since the first list, or one that couldn't be opened or stopped and is still there, runs on.
				if (!ListThreads(query, buffer, again)) {
					out = { Applied::kBusy };
				} else {
					for (const auto id : again) {
						if (id != self && std::ranges::find(held, id) == held.end()) {
							out = { Applied::kBusy };
							break;
						}
					}
				}
			}
			if (out.applied == Applied::kDone) {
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
			return out;
		}

		std::string Hex(std::span<const std::uint8_t> a_bytes)
		{
			std::string out;
			for (const auto b : a_bytes) {
				out += std::format("{}{:02X}", out.empty() ? "" : " ", b);
			}
			return out;
		}

		// The stub's stretches with frames, given to the system so stack walks step over it (Stub::SAVE_UNWIND).
		void Unwind(std::size_t a_i, std::uintptr_t a_stub, const Stub::Code& a_code)
		{
			auto& state = states[a_i];
			if (state.unwound) {
				return;
			}
			const auto rva = static_cast<DWORD>(a_stub - memory);
			auto*      entries = &functions[2 * a_i];
			entries[0] = { .BeginAddress = rva + a_code.saveBegin, .EndAddress = rva + a_code.saveEnd, .UnwindData = static_cast<DWORD>(SAVE_UNWIND_AT) };
			DWORD count = 1;
			if (a_code.wrapEnd > a_code.wrapBegin) {
				entries[1] = { .BeginAddress = rva + a_code.wrapBegin, .EndAddress = rva + a_code.wrapEnd, .UnwindData = static_cast<DWORD>(WRAP_UNWIND_AT) };
				count = 2;
			}
			state.unwound = RtlAddFunctionTable(entries, count, memory) != FALSE;
			if (!state.unwound) {
				host->Warn(std::format("EngineTrace: {}'s stub has no unwind data (RtlAddFunctionTable failed): stack walks stop at it", PROBES[a_i].name));
			}
		}

		// Probe a_i's stub written and its patch made ready; or why not (1.11.240's bytes not there, no room, out of reach).
		std::string Prepare(std::size_t a_i, Patch& a_patch)
		{
			const auto& probe = PROBES[a_i];
			const auto  image = ImageBase();
			imageEnd = image + reinterpret_cast<const IMAGE_NT_HEADERS*>(image + reinterpret_cast<const IMAGE_DOS_HEADER*>(image)->e_lfanew)->OptionalHeader.SizeOfImage;
			imageBegin = image;
			const REL::ID id{ probe.id };
			const bool    offset = probe.kind == Kind::kCall || probe.kind == Kind::kWrap;  // the place is at + past the ID's function
			if (static_cast<std::uint32_t>(id.offset()) != (offset ? probe.rva - probe.at : probe.rva)) {
				return std::format("the Address Library puts ID {} at +{:X}, not where 1.11.240 has it", probe.id, id.offset());
			}
			const auto base = id.address();
			std::uintptr_t next = 0;
			std::span<const std::uint8_t> moved;
			Stub::Place place;
			switch (probe.kind) {
			case Kind::kEntry:
			case Kind::kWrap:
				{
					const auto at = probe.kind == Kind::kWrap ? base + probe.at : base;
					moved = { probe.moved.data(), probe.movedSize };
					if (std::memcmp(reinterpret_cast<const void*>(at), moved.data(), moved.size()) != 0) {
						return std::format("it begins {}, not as 1.11.240 has it (another plugin's hook?)", Hex({ reinterpret_cast<const std::uint8_t*>(at), moved.size() }));
					}
					next = at + moved.size();
					place.movedFrom = at;
					place.ripDisp = probe.ripDisp;
					a_patch.at = at;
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
				moved, next, place, probe.kind == Kind::kWrap);
			if (!code) {
				return "its stub can't be built here (a moved read out of reach)";
			}
			std::memcpy(reinterpret_cast<void*>(state.stub), code->bytes.data(), code->size);
			FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(state.stub), code->size);
			Unwind(a_i, state.stub, *code);

			a_patch.probe = a_i;
			if (probe.kind == Kind::kSlot) {
				std::memcpy(a_patch.bytes.data(), &state.stub, sizeof(state.stub));
				a_patch.size = sizeof(state.stub);
				return {};
			}
			const auto branch = probe.kind == Kind::kCall ? Stub::CallTo(a_patch.at, state.stub) : Stub::Jump(a_patch.at, state.stub);
			if (!branch) {
				return "the stub is out of a jump's reach";
			}
			std::memcpy(a_patch.bytes.data(), branch->data(), branch->size());
			a_patch.size = branch->size();
			return {};
		}

		void Refuse(std::size_t a_i, std::string a_why)
		{
			states[a_i].refused = std::move(a_why);
			host->Warn(std::format("EngineTrace: {} refused: {}", PROBES[a_i].name, states[a_i].refused));
		}

		// The probes not in yet, put in: each checked, then all patched at once. A probe a thread keeps standing in through
		// PATCH_TRIES tries is refused by itself and the rest tried again. What was done, for the reply.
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
				std::memcpy(reinterpret_cast<void*>(memory + SAVE_UNWIND_AT), Stub::SAVE_UNWIND.data(), Stub::SAVE_UNWIND.size());
				std::memcpy(reinterpret_cast<void*>(memory + WRAP_UNWIND_AT), Stub::WRAP_UNWIND.data(), Stub::WRAP_UNWIND.size());
				memoryUsed = HEADER;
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
					Refuse(i, std::move(why));
					++refused;
					continue;
				}
				patches.push_back(patch);
			}
			int     tries = 0;
			Outcome outcome{ Applied::kDone };
			while (!patches.empty()) {
				int round = 0;
				while (round++ < PATCH_TRIES && (outcome = Apply(patches)).applied == Applied::kBusy) {
					Sleep(1);
				}
				tries += round;
				if (outcome.applied != Applied::kBusy || outcome.busyPatch >= patches.size()) {
					break;
				}
				Refuse(patches[outcome.busyPatch].probe, std::format("a thread stayed inside its first instructions through {} tries", PATCH_TRIES));
				++refused;
				patches.erase(patches.begin() + static_cast<std::ptrdiff_t>(outcome.busyPatch));
			}
			for (const auto& patch : patches) {
				auto&       state = states[patch.probe];
				const auto& probe = PROBES[patch.probe];
				if (outcome.applied == Applied::kDone) {
					state.in = true;
					state.refused.clear();
					host->Info(std::format("EngineTrace: {} put in ({} at +{:X}{})", probe.name, Probes::KindName(probe.kind), probe.rva,
						probe.kind == Kind::kEntry || probe.kind == Kind::kWrap ? std::format(", {} bytes moved", probe.movedSize) :
						probe.kind == Kind::kSlot                              ? std::format(", slot 0x{:X}", probe.at) :
                                                                                 std::string{}));
				} else {
					Refuse(patch.probe, outcome.applied == Applied::kBusy ? std::format("a thread of the game could not be stopped, or kept starting, through {} tries", PATCH_TRIES) :
					                                                        "its page could not be made writable, or the game's threads could not be listed");
					++refused;
				}
			}
			return std::format("patched={} refused={} tries={}", outcome.applied == Applied::kDone ? patches.size() : 0, refused, tries);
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
			return std::format("enginetrace={} selected={} in={} refused={} of={} filter={} ring={}/{} dropped={} lost={} frame={}", recorder.on.load() ? "on" : "off", selected, in, refused,
				COUNT, recorder.filter.Describe(), ring ? ring->Written() - ring->Dropped() : 0, ring ? ring->Capacity() : 0, ring ? ring->Dropped() : 0, ring ? ring->Lost() : 0, Frame32());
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
			"order <a> <b> [same] | between <span> <probe,...> | window <open> <close> <probe,...> [outside]";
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
			const auto taken = recorder.Take();
			const bool same = words.size() == 4;
			return Trace::Describe(Order(taken.rows, a, b, same), words[1], words[2], same, taken.evidence);
		}
		if (verb == "between" && words.size() == 3) {
			std::string error;
			const auto  span = Index(words[1], error);
			const auto  inside = ProbeList(words[2], error);
			if (!error.empty() || !inside) {
				return error;
			}
			const auto& probe = PROBES[span];
			if (probe.kind != Kind::kWrap && !(probe.kind == Kind::kMark && probe.mark == MarkId::kFrame)) {
				return std::format("error: {} has no begin and end rows (a wrap probe, or f4mp_frame)", probe.name);
			}
			const auto taken = recorder.Take();
			return Trace::Describe(Inside(taken.rows, span, *inside), words[1], taken.evidence);
		}
		if (verb == "window" && (words.size() == 4 || (words.size() == 5 && words[4] == "outside"))) {
			std::string error;
			const auto  open = Index(words[1], error);
			const auto  close = Index(words[2], error);
			const auto  listed = ProbeList(words[3], error);
			if (!error.empty() || !listed) {
				return error;
			}
			const auto taken = recorder.Take();
			return Trace::Describe(Windows(taken.rows, open, close, *listed), words[1], words[2], words.size() == 5, taken.evidence);
		}
		return std::string{ USAGE };
	}
}
