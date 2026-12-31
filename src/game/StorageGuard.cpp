#include "game/StorageGuard.h"

#include "Text.h"
#include "game/FrameLoans.h"
#include "game/Gifts.h"
#include "game/HookChain.h"
#include "game/Hud.h"
#include "game/StorageGate.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <format>
#include <mutex>
#include <utility>
#include <vector>

namespace StorageGuard
{
	namespace
	{
		// The quick list's button (+A09F60, ID 2221649) calls its take (+A0A5C0, ID 2221653) at +A09FC3, for a plain and a stealing
		// take only: its other uses (a companion's trade, a power armor's core, workshop mode) go elsewhere. The take moves the
		// item itself, with no activation and no menu opened, and answers nothing; not called, the list stays as it is. Its one
		// argument is the list's own object, whose handle at +0xD0 is the container it takes from. Read from the reference, not run.
		constexpr REL::ID     QUICK_LIST_BUTTON{ 2221649 };
		constexpr REL::ID     QUICK_LIST_TAKE{ 2221653 };
		constexpr std::size_t QUICK_LIST_TAKE_CALL = 0x63;
		constexpr std::size_t QUICK_LIST_CONTAINER = 0xD0;
		constexpr std::size_t CALL_STUB = 14;  // what a write_call<5> takes of the trampoline
		constexpr std::size_t MAX_NOTES = 256;

		using QuickTakeFn = void (*)(void*);
		QuickTakeFn originalQuickTake = nullptr;

		std::atomic<bool> sharing{ false };
		std::atomic<bool> gear{ false };

		std::mutex                     lock;
		StorageGate::Containers        containers;  // under lock, as the next two
		StorageGate::Told              told;
		std::vector<StorageGate::Note> notes;

		std::atomic<std::uint32_t> refused{ 0 };
		std::atomic<std::uint32_t> noted{ 0 };
		std::atomic<std::uint32_t> unknown{ 0 };  // moves of which nobody can say what they took

		thread_local StorageGate::Note* moving = nullptr;  // the noted move this thread is making

		struct Moving
		{
			explicit Moving(StorageGate::Note& a_note) :
				outer(std::exchange(moving, &a_note))
			{}
			~Moving() { moving = outer; }
			Moving(const Moving&) = delete;
			Moving& operator=(const Moving&) = delete;

			StorageGate::Note* outer;
		};

		void QuickTakeHook(void* a_list)
		{
			// Before anything of ours: with no shared storage there is nothing to ask.
			if (!a_list || !sharing.load()) {
				originalQuickTake(a_list);
				return;
			}
			const auto container = reinterpret_cast<const RE::ObjectRefHandle*>(static_cast<const std::byte*>(a_list) + QUICK_LIST_CONTAINER)->get();
			(void)Through(container.get(), [a_list] { originalQuickTake(a_list); });
		}
	}

	void SetSharing(bool a_on) { sharing = a_on; }
	void SetGear(bool a_on) { gear = a_on; }

	void OnAccess(const Protocol::StorageAccessRight& a_right)
	{
		std::scoped_lock l{ lock };
		containers.Take(a_right);
	}

	void SetKept(std::uint32_t a_container, bool a_kept)
	{
		std::scoped_lock l{ lock };
		containers.Keep(a_container, a_kept);
	}

	void ForgetKept()
	{
		std::scoped_lock l{ lock };
		containers.ForgetKept();
	}

	void Clear()
	{
		sharing = false;
		std::scoped_lock l{ lock };
		containers.Clear();
		notes.clear();
	}

	bool Through(RE::TESObjectREFR* a_container, const std::function<void()>& a_run)
	{
		const bool on = sharing.load();
		if (!a_container || !on) {
			a_run();
			return true;
		}
		const auto id = a_container->GetFormID();
		auto       answer = StorageGate::Answer::kRun;
		bool       tell = false;
		{
			std::scoped_lock l{ lock };
			answer = StorageGate::Judge(containers.Of(id, on, gear.load()));
			tell = answer == StorageGate::Answer::kRefuse && told.Tell(id, StorageGate::Told::Clock::now());
		}
		switch (answer) {
		case StorageGate::Answer::kRefuse:
			refused.fetch_add(1);
			if (tell) {
				REX::INFO("StorageGuard: a move at {:08X} refused: its owner doesn't let our player use it", id);
				Hud::Notify(Text::Get("storage.no_access"));
			}
			return false;
		case StorageGate::Answer::kRunNoted:
			{
				StorageGate::Note note{ .container = id, .before = Gifts::ReadStacks(a_container, 0), .after = {}, .events = {} };
				{
					Moving scope{ note };
					a_run();
				}
				note.after = Gifts::ReadStacks(a_container, 0);
				noted.fetch_add(1);
				std::scoped_lock l{ lock };
				if (notes.size() < MAX_NOTES) {
					notes.push_back(std::move(note));
				} else {
					unknown.fetch_add(1);
				}
				return true;
			}
		default:
			a_run();
			return true;
		}
	}

	void OnChanged(std::uint32_t a_from, std::uint32_t a_to, std::uint32_t a_item, std::int32_t a_count)
	{
		if (!moving || a_count <= 0 || a_from == a_to) {
			return;
		}
		if (a_to == moving->container) {
			moving->events.push_back({ a_item, a_count });
		} else if (a_from == moving->container) {
			moving->events.push_back({ a_item, -a_count });
		}
	}

	void Install()
	{
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("StorageGuard: no room for the quick list's hook ({} bytes free); a take there at a container shut to our player is undone after, not refused", trampoline.free_size());
			return;
		}
		const auto site = HookChain::Site(QUICK_LIST_BUTTON.id(), QUICK_LIST_TAKE_CALL, QUICK_LIST_TAKE.address());
		const auto found = HookChain::AtCall(site, QUICK_LIST_TAKE.address());
		if (!HookChain::Note(found, "StorageGuard: the quick list's take")) {
			REX::WARN("StorageGuard: the quick list's button doesn't call its take where 1.11.240 does (another plugin's patch?); a take there at a container shut to our player "
					  "is undone after, not refused");
			return;
		}
		originalQuickTake = reinterpret_cast<QuickTakeFn>(found.target);  // set before the patch, so the hook never finds none
		trampoline.write_call<5>(site, &QuickTakeHook);
		REX::INFO("StorageGuard: the quick list's take hooked ({:X}+{:X})", QUICK_LIST_BUTTON.address(), QUICK_LIST_TAKE_CALL);
	}

	void Frame()
	{
		std::vector<StorageGate::Note> made;
		{
			std::scoped_lock l{ lock };
			made.swap(notes);
		}
		for (auto& note : made) {
			// What a friend lent is known on this thread only (FrameLoans).
			for (auto* stacks : { &note.before, &note.after }) {
				if (*stacks) {
					for (auto& stack : **stacks) {
						stack.lent = FrameLoans::IsLentItem(stack.base, stack.name);
					}
				}
			}
			const auto settled = StorageGate::Settle(note);
			if (!settled) {
				unknown.fetch_add(1);
				REX::WARN("StorageGuard: {:08X} couldn't be read as our player moved something there: which weapon or armor it was isn't known", note.container);
				continue;
			}
			for (const auto& one : *settled) {
				if (!one.moved.agrees) {
					unknown.fetch_add(1);
					REX::WARN("StorageGuard: {} of {:08X} at {:08X}, but its stacks show {} kinds changed: which one it was isn't known", one.count, one.base, note.container,
						one.moved.changes.size());
				}
			}
		}
	}

	std::string Describe()
	{
		return std::format("guard: quick={} refused={} noted={} unknown={}", originalQuickTake != nullptr, refused.load(), noted.load(), unknown.load());
	}
}
