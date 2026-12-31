#include "game/StorageGuard.h"

#include "Text.h"
#include "MainThread.h"
#include "game/FrameLoans.h"
#include "game/GearMoves.h"
#include "game/Gifts.h"
#include "game/HookChain.h"
#include "game/Hud.h"
#include "game/PileStacks.h"
#include "game/Storage.h"
#include "game/StorageGate.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

namespace StorageGuard
{
	namespace
	{
		// The quick list's button (+A09F60, ID 2221649) calls its take (+A0A5C0, ID 2221653) at +A09FC3, for a plain and a stealing
		// take only: its other uses (a companion's trade, a power armor's core, workshop mode) go elsewhere. The take moves the
		// item itself, with no activation and no menu opened, and answers nothing; not called, the list stays as it is. Its one
		// argument is the list's own object, whose handle at +0xD0 is the container it takes from. Read from the reference, its call sites confirmed in the exe, not run.
		constexpr REL::ID     QUICK_LIST_BUTTON{ 2221649 };
		constexpr REL::ID     QUICK_LIST_TAKE{ 2221653 };
		constexpr std::size_t QUICK_LIST_TAKE_CALL = 0x63;
		constexpr std::size_t QUICK_LIST_CONTAINER = 0xD0;
		constexpr std::size_t CALL_STUB = 14;  // what a write_call<5> takes of the trampoline
		constexpr std::size_t MAX_NOTES = 16384;  // between two frames: far more than a take all makes, and trimmed they are small

		// A companion our player tells to loot a container does it in one go (+C750B0, ID 2229922), once for an order. Its loop asks
		// +506030 (ID 2200986) for the next thing to take, with other filters at six places; each time that names one it is moved over and
		// the loop asks again. The first "nothing there" ends it, and the companion says and does what they do at an empty container. So a
		// container shut to our player is an empty one to them: nothing moved, and it can't go round again. That function also makes a
		// container's leveled things and may note a theft as it looks; not called, neither happens. Read from the reference, its call sites confirmed in the exe, not run.
		constexpr REL::ID                    COMPANION_LOOTS{ 2229922 };
		constexpr REL::ID                    NEXT_TO_TAKE{ 2200986 };
		constexpr std::array<std::size_t, 6> NEXT_TO_TAKE_CALLS{ 0x19A, 0x1BD, 0x1E9, 0x5EA, 0x616, 0x642 };

		using NextToTakeFn = void* (*)(RE::TESObjectREFR* a_from, RE::TESObjectREFR* a_companion, bool a_filter, void* a_keyword, bool a_quiet);
		NextToTakeFn originalNextToTake = nullptr;
		std::size_t  nextToTakeHooked = 0;

		// A fighting NPC looks around for a better weapon (+F09250, ID 2241000): a search answers with those near it, loose ones and ones in
		// containers, and each is weighed by itself (+F09540, ID 2241002), with the reference it lies at. That answers nothing, and adds the
		// weapon to those to choose from if it is any good. Not called for one, that one is no choice; with none left the NPC fights on with
		// what they have. It looks again later, as it does at a place without weapons. For a weapon without ammo it searches for that too
		// (+F09771 and +F09EC8), and may find it in a container of the pile: left alone, an ordinary take. The host's game tells the
		// session of it (kReportOthersTook, 297), which pays friends' shares back. Read from the reference, its call sites confirmed in the exe, not run.
		constexpr REL::ID     WEAPONS_NEAR{ 2241000 };
		constexpr REL::ID     WEIGH_WEAPON{ 2241002 };
		constexpr std::size_t WEIGH_WEAPON_CALL = 0x120;

		using WeighWeaponFn = void (*)(void* a_search, RE::TESObjectREFR* a_at, void* a_weapon, float a_distanceSquared, void* a_who);
		WeighWeaponFn originalWeighWeapon = nullptr;

		using QuickTakeFn = void (*)(void*);
		QuickTakeFn originalQuickTake = nullptr;

		std::atomic<bool> sharing{ false };
		std::atomic<bool> gear{ false };
		std::atomic<bool> weaponsInPile{ false };  // both, and there is a container of the pile: asked first for every fighting NPC

		std::mutex                     lock;
		StorageGate::Containers        containers;  // under lock, as the next three
		StorageGate::Told              told;
		std::vector<StorageGate::Note> notes;
		PileStacks::Events             unnoted;  // weapons and armor of the pile's containers that moved with no note of ours: a script's, an NPC's
		PileStacks::Book               looked;   // the main thread's, without the lock: what each held when we last looked
		std::multiset<std::uint32_t>   running;  // where a noted move is being made
		bool                           fullLogged = false;

		std::atomic<std::uint32_t> refused{ 0 };
		std::atomic<std::uint32_t> companionRefused{ 0 };  // orders
		std::atomic<std::uint32_t> passedOver{ 0 };        // weapons in the pile that no NPC may choose
		std::atomic<std::uint32_t> noted{ 0 };
		std::atomic<std::uint32_t> unknown{ 0 };  // moves of which nobody can say what they took
		std::int64_t               npcKnown = 0;    // weapons and armor NPCs took out of the pile, told by their kind (the main thread's)...
		std::int64_t               npcUnknown = 0;  // ...and those nobody can tell the kind of: no share was paid back for them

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

		// On whatever thread the companion's package runs. Each refusal ends its order, so our player is told each time.
		void* NextToTakeHook(RE::TESObjectREFR* a_from, RE::TESObjectREFR* a_companion, bool a_filter, void* a_keyword, bool a_quiet)
		{
			if (a_from && sharing.load()) {
				const auto id = a_from->GetFormID();
				bool       refuse = false;
				{
					std::scoped_lock l{ lock };
					refuse = StorageGate::Judge(containers.Of(id, true, gear.load())) == StorageGate::Answer::kRefuse;
				}
				if (refuse) {
					companionRefused.fetch_add(1);
					REX::INFO("StorageGuard: a companion told to loot {:08X} finds nothing: its owner doesn't let our player use it", id);
					Hud::Notify(Text::Get("storage.no_access"));
					return nullptr;
				}
			}
			return originalNextToTake(a_from, a_companion, a_filter, a_keyword, a_quiet);
		}

		// For every fighting NPC who looks, on any thread. A weapon on the ground is its own reference, and no container.
		void WeighWeaponHook(void* a_search, RE::TESObjectREFR* a_at, void* a_weapon, float a_distanceSquared, void* a_who)
		{
			if (a_at && weaponsInPile.load()) {
				const auto id = a_at->GetFormID();
				bool       pass = false;
				{
					std::scoped_lock l{ lock };
					pass = StorageGate::PassedOver(containers.Of(id, sharing.load(), gear.load()));
				}
				if (pass) {
					passedOver.fetch_add(1);
					return;
				}
			}
			originalWeighWeapon(a_search, a_at, a_weapon, a_distanceSquared, a_who);
		}

		// Under lock: after anything of it changed.
		void NoteWeapons() { weaponsInPile = sharing.load() && gear.load() && containers.AnyKept(); }

		void InstallWeighWeapon()
		{
			auto& trampoline = REL::GetTrampoline();
			if (trampoline.free_size() < CALL_STUB) {
				REX::WARN("StorageGuard: no room for the NPCs' hook ({} bytes free); one who fights may take a weapon out of shared storage, and a friend's is put back", trampoline.free_size());
				return;
			}
			const auto site = HookChain::Site(WEAPONS_NEAR.id(), WEIGH_WEAPON_CALL, WEIGH_WEAPON.address());
			const auto found = HookChain::AtCall(site, WEIGH_WEAPON.address());
			if (!HookChain::Note(found, "StorageGuard: the weapons a fighting NPC finds")) {
				REX::WARN("StorageGuard: a fighting NPC's look for weapons doesn't weigh them where 1.11.240 does (another plugin's patch?); one may take a weapon out of shared "
						  "storage, and a friend's is put back");
				return;
			}
			originalWeighWeapon = reinterpret_cast<WeighWeaponFn>(found.target);  // set before the patch, so the hook never finds none
			trampoline.write_call<5>(site, &WeighWeaponHook);
			REX::INFO("StorageGuard: a fighting NPC's look for weapons hooked ({:X}+{:X})", WEAPONS_NEAR.address(), WEIGH_WEAPON_CALL);
		}

		void InstallQuickTake()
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

		void InstallNextToTake()
		{
			auto& trampoline = REL::GetTrampoline();
			if (trampoline.free_size() < CALL_STUB) {
				REX::WARN("StorageGuard: no room for the companion's hook ({} bytes free); what one takes from a container shut to our player is undone after, not refused", trampoline.free_size());
				return;
			}
			// One hook and one original for the six (HookChain::Pick).
			std::array<std::uintptr_t, NEXT_TO_TAKE_CALLS.size()>   sites{};
			std::array<HookChain::Found, NEXT_TO_TAKE_CALLS.size()> found{};
			for (std::size_t i = 0; i < sites.size(); ++i) {
				sites[i] = HookChain::Site(COMPANION_LOOTS.id(), NEXT_TO_TAKE_CALLS[i], NEXT_TO_TAKE.address());
				found[i] = HookChain::AtCall(sites[i], NEXT_TO_TAKE.address());
			}
			const auto pick = HookChain::Pick(found, NEXT_TO_TAKE.address());
			for (std::size_t i = 0; i < sites.size(); ++i) {
				if (HookChain::Joins(found[i], pick)) {
					HookChain::Note(found[i], "StorageGuard: what a companion told to loot finds");
					if (!originalNextToTake) {
						originalNextToTake = reinterpret_cast<NextToTakeFn>(found[i].target);  // set before the patch, so the hook never finds none
					}
					trampoline.write_call<5>(sites[i], &NextToTakeHook);
					++nextToTakeHooked;
				}
			}
			if (nextToTakeHooked < sites.size()) {
				REX::WARN("StorageGuard: {} of the 6 places where a companion told to loot asks for the next thing call it where 1.11.240 does (another plugin's patch?); what one takes "
						  "by the others from a container shut to our player is undone after, not refused",
					nextToTakeHooked);
			} else {
				REX::INFO("StorageGuard: a companion's looting hooked at 6 places ({:X})", COMPANION_LOOTS.address());
			}
		}

		// Whether each of what may move here has a number, or can get one: said before anything moves. (The numbers are the main thread's, as the
		// menu's moves are. One elsewhere isn't known, and is told as that.)
		[[nodiscard]] bool CanName(const StorageGate::Note& a_note, std::uint32_t a_base)
		{
			auto& gun = Storage::Gear();
			if (!MainThread::IsMain() || !gun.Full()) {
				return true;
			}
			const auto carried = a_base != 0 ? Gifts::ReadStacks(RE::PlayerCharacter::GetSingleton(), a_base) : std::nullopt;
			return a_note.before && gun.Numbered(*a_note.before) && (!carried || gun.Numbered(*carried));
		}

		[[nodiscard]] bool IsGear(const RE::TESForm* a_form)
		{
			return a_form && (a_form->GetFormType() == RE::ENUM_FORM_ID::kWEAP || a_form->GetFormType() == RE::ENUM_FORM_ID::kARMO);
		}
	}

	void SetSharing(bool a_on)
	{
		std::scoped_lock l{ lock };
		sharing = a_on;
		NoteWeapons();
	}

	void SetGear(bool a_on)
	{
		std::scoped_lock l{ lock };
		gear = a_on;
		NoteWeapons();
	}

	void OnAccess(const Protocol::StorageAccessRight& a_right)
	{
		std::scoped_lock l{ lock };
		containers.Take(a_right);
	}

	void SetKept(std::uint32_t a_container, bool a_kept)
	{
		std::scoped_lock l{ lock };
		containers.Keep(a_container, a_kept);
		NoteWeapons();
	}

	void ForgetKept()
	{
		std::scoped_lock l{ lock };
		containers.ForgetKept();
		NoteWeapons();
	}

	void Clear()
	{
		sharing = false;
		std::scoped_lock l{ lock };
		containers.Clear();
		NoteWeapons();
		notes.clear();
		unnoted = {};
		looked.Clear();
	}

	bool Through(RE::TESObjectREFR* a_container, const std::function<void()>& a_run, const std::function<const RE::TESForm*()>& a_what)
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
				const auto what = a_what ? a_what() : nullptr;
				if (what && !IsGear(what)) {
					a_run();  // told by its base alone, as ever
					return true;
				}
				const auto        base = what ? what->GetFormID() : 0;
				StorageGate::Note note{ .container = id, .base = base, .before = Gifts::ReadStacks(a_container, base), .after = {}, .events = {} };
				if (!CanName(note, base)) {
					refused.fetch_add(1);
					REX::WARN("StorageGuard: a move at {:08X} refused: more kinds of weapons and armor came up in this run of the game than there are numbers for", id);
					Hud::Notify(Text::Get("storage.too_many_kinds"));
					return false;
				}
				{
					std::scoped_lock l{ lock };
					running.insert(id);
				}
				{
					Moving scope{ note };
					a_run();
				}
				note.after = Gifts::ReadStacks(a_container, base);
				StorageGate::Trim(note);
				noted.fetch_add(1);
				std::scoped_lock l{ lock };
				running.erase(running.find(id));
				if (notes.size() < MAX_NOTES) {
					notes.push_back(std::move(note));
				} else {
					unnoted.Lost(id);
					unknown.fetch_add(1);
					if (!std::exchange(fullLogged, true)) {
						REX::WARN("StorageGuard: more than {} moves at shared containers in one frame: which weapon or armor the rest took isn't known", MAX_NOTES);
					}
				}
				return true;
			}
		default:
			a_run();
			return true;
		}
	}

	bool OnChanged(std::uint32_t a_from, std::uint32_t a_to, std::uint32_t a_item, std::int32_t a_count)
	{
		if (a_count <= 0 || a_from == a_to || !weaponsInPile.load()) {
			return false;
		}
		const bool is = IsGear(RE::TESForm::GetFormByID(a_item));
		const auto here = moving ? moving->container : 0;
		if (here != 0 && (a_to == here || a_from == here)) {
			moving->events.push_back({ a_item, a_to == here ? a_count : -a_count, is });
		}
		if (!is) {
			return false;
		}
		std::scoped_lock l{ lock };
		bool             ours = false;
		for (const auto at : { a_from, a_to }) {
			if (at != 0 && containers.IsKept(at)) {
				ours = true;
				if (at != here) {
					unnoted.Moved(at, a_item, at == a_to ? a_count : -a_count, at == a_to ? a_from : a_to);
				}
			}
		}
		return ours;
	}

	void Install()
	{
		InstallQuickTake();
		InstallNextToTake();
		InstallWeighWeapon();
	}

	Taken Take(const std::function<PileStacks::By(std::uint32_t)>& a_by)
	{
		std::vector<StorageGate::Note> made;
		PileStacks::Events             others;
		Taken                          out;
		{
			std::scoped_lock l{ lock };
			made.swap(notes);
			others = std::exchange(unnoted, {});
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
			const auto found = GearMoves::Of(note, Storage::Gear(), [&](const auto& a_entry) { return Gifts::Touches(note.container, GearStacks::GiftClassOf(a_entry)); });
			out.moves.insert(out.moves.end(), found.moves.begin(), found.moves.end());
			if (found.again) {
				unknown.fetch_add(static_cast<std::uint32_t>(found.unknown));
				REX::WARN("StorageGuard: our player moved {} kinds of weapon or armor at {:08X} of which it isn't known which one it was: not told, and the container is looked at again", found.unknown,
					note.container);
				out.again.insert(note.container);
			}
		}
		if (!Storage::KeepsPile()) {
			for (const auto& [container, bases] : others.All()) {
				out.again.insert(container);  // the true copy is the host's: its contents are asked for again
			}
			return out;
		}
		const auto gift = [](std::uint32_t a_container, const auto& a_entry) { return Gifts::Touches(a_container, GearStacks::GiftClassOf(a_entry)); };
		for (const auto& [container, found] : looked.Take(others, made, [](std::uint32_t a_container) { return Gifts::AllStacks(a_container, 0); }, a_by, Storage::Gear(), gift)) {
			out.moves.insert(out.moves.end(), found.moves.begin(), found.moves.end());
			npcKnown += found.npcKnown;
			npcUnknown += found.npcUnknown;
			unknown.fetch_add(static_cast<std::uint32_t>(found.unknown));
			if (found.npcUnknown != 0 || found.unknown != 0) {
				REX::WARN("StorageGuard: at {:08X} NPCs took {} and our player or companion moved {} weapons or armor of which it isn't known which they were: not told, no share is paid back for them, and the container is listed again",
					container, found.npcUnknown, found.unknown);
			}
			if (found.again) {
				out.again.insert(container);
			}
		}
		return out;
	}

	void Look(std::uint32_t a_container, bool a_changed)
	{
		// Before what moved there is told it is told from the last look: this one has it already.
		if (weaponsInPile.load() && (a_changed || !MovedAt(a_container))) {
			looked.Keep(a_container, Gifts::AllStacks(a_container, 0));
		}
	}

	void OnLoad()
	{
		looked.Clear();
		std::set<std::uint32_t> kept;
		{
			std::scoped_lock l{ lock };
			notes.clear();
			unnoted = {};
			kept = containers.Kept();
		}
		// What an NPC takes before the first listing is told too.
		if (Storage::KeepsPile()) {
			for (const auto container : kept) {
				Look(container, false);
			}
		}
	}

	bool MovedAt(std::uint32_t a_container)
	{
		if (!weaponsInPile.load()) {
			return false;
		}
		std::scoped_lock l{ lock };
		return running.contains(a_container) || unnoted.At(a_container) || std::ranges::contains(notes, a_container, &StorageGate::Note::container);
	}

	std::string Describe()
	{
		return std::format("guard: quick={} companion={}/6 npc={} refused={}+{} passed={} noted={} unknown={} npcGuns={}+{}?", originalQuickTake != nullptr, nextToTakeHooked, originalWeighWeapon != nullptr, refused.load(),
			companionRefused.load(), passedOver.load(), noted.load(), unknown.load(), npcKnown, npcUnknown);
	}
}
