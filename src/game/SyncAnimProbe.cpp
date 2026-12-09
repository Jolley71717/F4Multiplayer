#include "game/SyncAnimProbe.h"

#include "Config.h"
#include "game/SaveGuard.h"
#include "game/TextureFlush.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <excpt.h>
#include <format>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace SyncAnimProbe
{
	namespace
	{
		// 1.11.240, by Address Library ID (SyncAnimProbe.h: how each was read).
		constexpr REL::ID     IDLE_START{ 2231428 };  // the actor's idle start (+CE97A0): calls PAIR_START at +DB
		constexpr REL::ID     PAIR_START{ 2214431 };  // the manager's two-actor synced animation start (+811860)
		constexpr REL::ID     IDLE_RESTART{ 2231432 };  // its sibling (+CE9A70, called through a pointer): calls PAIR_START at +3D
		constexpr std::size_t FIRST_CALL = 0xDB;
		constexpr std::size_t SECOND_CALL = 0x3D;
		constexpr std::size_t CALL_STUB = 14;         // what a write_call<5> takes of the trampoline
		constexpr std::size_t LOGGED = 40;            // starts logged per run; Describe counts the rest
		constexpr std::size_t KEPT = 6;               // the last starts Describe shows

		// The request PAIR_START reads, as far as it is known.
		constexpr std::size_t FIRST_ACTOR = 0x08;
		constexpr std::size_t SECOND_ACTOR = 0x10;
		constexpr std::size_t FIRST_PART = 0x28;
		constexpr std::size_t SECOND_PART = 0x30;
		constexpr std::size_t IDLE = 0x48;  // the paired idle (the rig, 2026-12-08)

		// The starts not taken yet (TakeStarts): a frame's worth, a handful at most.
		constexpr std::size_t STARTS_MAX = 16;
		std::mutex            startsLock;
		std::vector<Start>    starts;
		// When each actor was last in a start we saw (StartedLately), a few hundred at most.
		constexpr std::size_t                                         STARTED_ON_MAX = 256;
		std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point> startedOn;

		using StartFn = bool (*)(void*, std::byte*, bool*);
		StartFn originalStart = nullptr;

		std::atomic<bool>          installed{ false };
		std::atomic<std::uint32_t> started{ 0 };
		std::atomic<std::uint32_t> refused{ 0 };
		std::atomic<std::uint32_t> nothingNew{ 0 };  // said yes, started nothing new

		std::mutex              lastLock;
		std::deque<std::string> last;

		// A start's two actors, read again on the main thread after it: at the start itself the idle start hasn't set
		// the process's idle or the kill-move mark yet (rig, 2026-12-08: every start read none and false, even the kill
		// moves pairidle played).
		using Clock = std::chrono::steady_clock;
		constexpr std::array<std::chrono::milliseconds, 2> LATER{ std::chrono::milliseconds(150), std::chrono::milliseconds(700) };
		constexpr std::size_t                              PENDING_MAX = 16;
		constexpr std::size_t                              PROCESS_SCAN = sizeof(RE::MiddleHighProcessData);  // scanned for idles
		constexpr std::size_t                              REQUEST_SCAN = 0x60;   // of the start's request, for idles
		constexpr std::uint32_t                            IN_PAIR_BIT = 1u << 21;  // ActorState +0C: in a paired animation

		struct Pending
		{
			std::uint32_t     number = 0;  // which start
			std::uint32_t     first = 0;
			std::uint32_t     second = 0;
			Clock::time_point at{};
			std::size_t       step = 0;  // of LATER
		};
		std::mutex          pendingLock;
		std::deque<Pending> pending;

		template <class T>
		T Read(const std::byte* a_at)
		{
			T value{};
			std::memcpy(&value, a_at, sizeof(T));
			return value;
		}

		std::uint32_t IdOf(const RE::TESForm* a_form)
		{
			return a_form ? a_form->GetFormID() : 0;
		}

		std::string IdleText(const RE::TESIdleForm* a_idle)
		{
			if (!a_idle) {
				return "none";
			}
			const auto editorId = a_idle->formEditorID.c_str();
			const auto event = a_idle->animEventName.c_str();
			return std::format("{:08X} {} ev={}", a_idle->GetFormID(), editorId && *editorId ? editorId : "?", event && *event ? event : "?");
		}

		// The vtable at an address, or 0 when it can't be read. No C++ objects here: __try needs a frame without unwinding.
		std::uintptr_t VtableAt(std::uintptr_t a_at)
		{
			__try {
				return *reinterpret_cast<const std::uintptr_t*>(a_at);
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return 0;
			}
		}

		// The idle a pointer-sized value points at, if it is one: a user-space, aligned address whose vtable is TESIdleForm's.
		const RE::TESIdleForm* IdleAt(std::uintptr_t a_value)
		{
			constexpr std::uintptr_t LOWEST = 0x10000;
			constexpr std::uintptr_t HIGHEST = 0x00007FFFFFFFFFFF;
			if (a_value < LOWEST || a_value > HIGHEST || (a_value & 7) != 0) {
				return nullptr;
			}
			return VtableAt(a_value) == RE::VTABLE::TESIdleForm[0].address() ? reinterpret_cast<const RE::TESIdleForm*>(a_value) : nullptr;
		}

		// Every idle a block of memory points at, by offset: where the game really keeps what an actor plays, whatever
		// CommonLib's layout says.
		std::string IdlesIn(const std::byte* a_block, std::size_t a_size)
		{
			std::string out;
			for (std::size_t offset = 0; offset + sizeof(std::uintptr_t) <= a_size; offset += sizeof(std::uintptr_t)) {
				if (const auto idle = IdleAt(Read<std::uintptr_t>(a_block + offset))) {
					out += std::format("{}+{:X}={}", out.empty() ? "" : ", ", offset, IdleText(idle));
				}
			}
			return out.empty() ? "none" : out;
		}

		// One actor of the pair: its form, its base, what its process says it plays, the engine's kill-move mark and the
		// paired-animation bit the start checks (ActorState +0C bit 21). With a_scan, every idle its process data points at.
		std::string ActorText(RE::TESObjectREFR* a_ref, bool a_scan)
		{
			const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return std::format("{:08X} (not an actor)", IdOf(a_ref));
			}
			const auto process = actor->currentProcess;
			const auto middle = process ? process->middleHigh : nullptr;
			const bool killMove = actor->boolFlags.all(RE::Actor::BOOL_FLAGS::kIsInKillMove);
			const auto state = reinterpret_cast<const std::byte*>(&static_cast<RE::ActorState&>(*actor));
			const bool inPair = (Read<std::uint32_t>(state + 0x0C) & IN_PAIR_BIT) != 0;
			auto       text = std::format("{:08X} base {:08X}{} current [{}] last [{}] killMove={} inPair={}", actor->GetFormID(),
						IdOf(actor->GetObjectReference()), actor->IsPlayerRef() ? " (player)" : "", IdleText(middle ? middle->currentIdle : nullptr),
						IdleText(middle ? middle->lastIdlePlayed : nullptr), killMove, inPair);
			if (a_scan) {
				text += std::format(" idles [{}]", middle ? IdlesIn(reinterpret_cast<const std::byte*>(middle), PROCESS_SCAN) : "no process data");
			}
			return text;
		}

		// In place of the idle start's call: the engine's start runs as it was, then a new pair is written down. The start
		// says yes without starting anything when an instance already holds both actors or the second part doesn't check
		// out; only a new instance sets the out byte (+811ACB), so that is what counts as a start.
		//
		// The idle start can run off the main thread: the other actor's process is read as it stands, which is good
		// enough for a log line (a probe, dev channel only).
		bool StartHook(void* a_manager, std::byte* a_request, bool* a_out)
		{
			const bool ok = originalStart(a_manager, a_request, a_out);
			if (!ok) {
				refused.fetch_add(1, std::memory_order_relaxed);
				return ok;
			}
			if (!a_out || !*a_out) {
				nothingNew.fetch_add(1, std::memory_order_relaxed);
				return ok;
			}
			const auto count = started.fetch_add(1, std::memory_order_relaxed) + 1;
			const auto first = Read<RE::TESObjectREFR*>(a_request + FIRST_ACTOR);
			const auto second = Read<RE::TESObjectREFR*>(a_request + SECOND_ACTOR);
			const auto idle = IdleAt(Read<std::uintptr_t>(a_request + IDLE));
			if (first && second) {
				const std::scoped_lock s{ startsLock };
				const auto             now = std::chrono::steady_clock::now();
				if (startedOn.size() >= STARTED_ON_MAX) {
					std::erase_if(startedOn, [now](const auto& a_entry) { return now - a_entry.second > std::chrono::minutes(1); });
				}
				if (startedOn.size() < STARTED_ON_MAX) {
					startedOn.insert_or_assign(first->GetFormID(), now);
					startedOn.insert_or_assign(second->GetFormID(), now);
				}
			}
			if (first && second && idle) {
				const std::scoped_lock s{ startsLock };
				if (starts.size() < STARTS_MAX) {
					starts.push_back({ first->GetFormID(), second->GetFormID(), idle->GetFormID() });
				}
			}
			if (!Config::Get().devChannel) {
				return ok;
			}
			auto text = std::format("{} | {} | parts {:X} {:X} | request idles [{}]", ActorText(first, false), ActorText(second, false),
					  Read<std::uintptr_t>(a_request + FIRST_PART), Read<std::uintptr_t>(a_request + SECOND_PART), IdlesIn(a_request, REQUEST_SCAN));
			if (count <= LOGGED) {
				const std::scoped_lock p{ pendingLock };
				if (pending.size() < PENDING_MAX) {
					pending.push_back({ count, IdOf(first), IdOf(second), Clock::now(), 0 });
				}
			}
			if (count <= LOGGED) {
				REX::INFO("SyncAnimProbe: a paired animation started (#{}): {}{}", count, text, count == LOGGED ? " (the last one logged; syncanims counts them)" : "");
			}
			const std::scoped_lock l{ lastLock };
			last.push_back(std::move(text));
			if (last.size() > KEPT) {
				last.pop_front();
			}
			return ok;
		}

		struct Site
		{
			const REL::ID& function;
			std::size_t    call;
		};
		const std::array<Site, 2> SITES{ Site{ IDLE_START, FIRST_CALL }, Site{ IDLE_RESTART, SECOND_CALL } };

		// Whether the call at the site is 1.11.240's call of the paired start.
		bool Checked(const Site& a_site)
		{
			const auto                  at = a_site.function.address() + a_site.call;
			std::array<std::uint8_t, 5> bytes{};
			std::memcpy(bytes.data(), reinterpret_cast<const void*>(at), bytes.size());
			if (TextureFlush::CallTarget(bytes, at) == PAIR_START.address()) {
				return true;
			}
			REX::WARN("SyncAnimProbe: +{:X}+{:X} doesn't call the paired start where 1.11.240 does (another plugin's patch?); left as it is",
				a_site.function.offset(), a_site.call);
			return false;
		}

		void HookSite(const Site& a_site)
		{
			const auto original = reinterpret_cast<StartFn>(REL::GetTrampoline().write_call<5>(a_site.function.address() + a_site.call, &StartHook));
			if (!originalStart) {
				originalStart = original;  // both sites call the same start
			}
		}
	}

	bool Install()
	{
		if (installed) {
			return true;
		}
		if (REL::GetTrampoline().free_size() < CALL_STUB) {
			REX::WARN("SyncAnimProbe: no room for the hook ({} bytes free); kill moves aren't shared", REL::GetTrampoline().free_size());
			return false;
		}
		// Both checked before either is written, so a half-hooked start never happens.
		for (const auto& site : SITES) {
			if (!Checked(site)) {
				return false;
			}
		}
		for (const auto& site : SITES) {
			HookSite(site);
		}
		installed = true;
		REX::INFO("SyncAnimProbe: paired animations (kill moves, sync kills, paired enters) are seen as they start{}", Config::Get().devChannel ? ", and logged" : "");
		return installed;
	}

	void Frame()
	{
		if (!installed) {
			return;
		}
		std::vector<Pending> due;
		{
			const std::scoped_lock p{ pendingLock };
			const auto             now = Clock::now();
			for (auto it = pending.begin(); it != pending.end();) {
				if (now - it->at < LATER[it->step]) {
					++it;
					continue;
				}
				due.push_back(*it);
				if (++it->step == LATER.size()) {
					it = pending.erase(it);
				} else {
					++it;
				}
			}
		}
		for (const auto& start : due) {
			const auto first = SaveGuard::LookUp(start.first);
			const auto second = SaveGuard::LookUp(start.second);
			REX::INFO("SyncAnimProbe: start #{} after {} ms: {} | {}", start.number, LATER[start.step].count(), ActorText(first, true),
				ActorText(second, true));
		}
	}

	bool InPair(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return false;
		}
		const auto state = reinterpret_cast<const std::byte*>(&static_cast<RE::ActorState&>(*a_actor));
		return (Read<std::uint32_t>(state + 0x0C) & IN_PAIR_BIT) != 0;
	}

	bool StartedLately(std::uint32_t a_actor, std::chrono::steady_clock::duration a_within)
	{
		const std::scoped_lock s{ startsLock };
		const auto             it = startedOn.find(a_actor);
		return it != startedOn.end() && std::chrono::steady_clock::now() - it->second <= a_within;
	}

	void ClearMark(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return;
		}
		// The word other ActorState setters change with a locked compare-exchange (+6166EC): cleared the same way, so no
		// other bit of it is lost to a write between our read and ours.
		auto& word = *reinterpret_cast<std::uint32_t*>(reinterpret_cast<std::byte*>(&static_cast<RE::ActorState&>(*a_actor)) + 0x0C);
		std::atomic_ref<std::uint32_t>{ word }.fetch_and(~IN_PAIR_BIT);
	}

	std::vector<Start> TakeStarts()
	{
		const std::scoped_lock s{ startsLock };
		return std::exchange(starts, {});
	}

	std::string Describe()
	{
		std::string out = std::format("installed={} started={} nothingNew={} refused={}", installed.load(), started.load(), nothingNew.load(), refused.load());
		const std::scoped_lock l{ lastLock };
		for (const auto& line : last) {
			out += " || " + line;
		}
		return out;
	}

	std::string PlayPaired(RE::Actor* a_actor, RE::TESIdleForm* a_idle, RE::TESObjectREFR* a_target)
	{
		const auto process = a_actor ? a_actor->currentProcess : nullptr;
		if (!process || !a_idle) {
			return "error: no actor with a process, or no idle";
		}
		const bool ok = process->PlayIdle(*a_actor, a_idle, a_target);
		return std::format("{} ({} on {:08X} with {:08X})", ok ? "playing" : "refused", IdleText(a_idle), a_actor->GetFormID(), IdOf(a_target));
	}
}
