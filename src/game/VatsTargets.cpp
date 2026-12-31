#include "game/VatsTargets.h"

#include "Config.h"
#include "game/Companions.h"
#include "game/HookChain.h"
#include "game/Puppets.h"
#include "game/SaveGuard.h"
#include "game/Spawns.h"
#include "game/VatsTargetRules.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <format>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace VatsTargets
{
	namespace
	{
		// 1.11.240, by Address Library ID (VatsTargetRules.h: how each was read).
		constexpr REL::ID IS_VALID_TARGET{ 2224729 };  // VATS's target check (+B16220): (const ActorHandle*, bool its 3D must be drawn)
		constexpr REL::ID POTENTIAL_TARGETS{ 4804507 };  // VATS's potential target list (+328FE00): BSTArray of 0x20-byte entries
		constexpr REL::ID GATHER{ 2224731 };            // the gather of potential targets (+B164B0)
		constexpr REL::ID REFERENCE_CHECK{ 2224730 };   // the reference's check (+B16380)
		constexpr REL::ID MENU_BUTTON{ 2224716 };       // VATSMenu::HandleMenuButton (+B154F0)
		constexpr REL::ID REFILL{ 2224725 };            // the potential target list's refill (+B15DC0)
		constexpr std::size_t CALL_STUB = 14;           // what a write_call<5> takes of the trampoline (the four calls share it)

		// The four sites, in VatsTargetRules::SITES's order (one ID each, so tools/addrcheck.ps1 checks each).
		constexpr std::array<const REL::ID*, VatsTargetRules::SITES.size()> SITE_FUNCTIONS{ &GATHER, &REFERENCE_CHECK, &MENU_BUTTON, &REFILL };

		// An entry of the potential target list, as the gather's add (+B22ED0) writes it.
		struct PotentialTarget
		{
			std::uint32_t  handle;    // 00: the actor's (or a projectile's) reference handle
			std::uint32_t  pad04;     // 04
			std::int64_t   unk08;     // 08: -1
			void*          effect;    // 10: its VatsEffectTarget (the highlight)
			float          distance;  // 18: from the camera
			bool           unk1C;     // 1C
		};
		static_assert(sizeof(PotentialTarget) == 0x20);

		struct PotentialList
		{
			PotentialTarget* data;      // 00
			std::uint32_t    capacity;  // 08
			std::uint32_t    pad0C;     // 0C
			std::uint32_t    size;      // 10
		};

		// Whether a_object is the game's object of that vtable.
		bool IsVtable(const void* a_object, const REL::ID& a_vtable)
		{
			return a_object && *static_cast<const std::uintptr_t*>(a_object) == a_vtable.address();
		}

		// The menu's targets, copied as plain data: the menu's update (on another thread) rebuilds them while a dev
		// command reads, so a read that faults ends the copy instead of the game. Forms are looked up after, outside it.
		struct MenuSnapshot
		{
			std::uint32_t                                       size = 0;
			std::uint32_t                                       read = 0;
			std::uint32_t                                       current = 0xFFFFFFFF;  // an index into ids
			std::array<std::uint32_t, VatsTargetRules::LISTED> ids{};
			std::array<std::uint32_t, VatsTargetRules::LISTED> order{};
		};

		struct GameArray
		{
			const void*   data;      // 00
			std::uint32_t capacity;  // 08
			std::uint32_t pad0C;     // 0C
			std::uint32_t size;      // 10
		};

		bool SnapshotMenu(const std::byte* a_object, MenuSnapshot* a_out)
		{
			__try {
				const auto targets = reinterpret_cast<const GameArray*>(a_object + VatsTargetRules::MENU_TARGETS);
				const auto refs = static_cast<RE::TESObjectREFR* const*>(targets->data);
				a_out->size = targets->size;
				a_out->read = VatsTargetRules::Readable(refs != nullptr, targets->size, targets->capacity, VatsTargetRules::LISTED);
				for (std::uint32_t i = 0; i < a_out->read; ++i) {
					a_out->ids[i] = refs[i] ? refs[i]->formID : 0;
				}
				const auto order = reinterpret_cast<const GameArray*>(a_object + VatsTargetRules::MENU_ORDER);
				const auto pairs = static_cast<const std::uint32_t*>(order->data);  // { index, distance } each
				const auto orderRead = VatsTargetRules::Readable(pairs != nullptr, order->size, order->capacity, VatsTargetRules::LISTED);
				for (std::uint32_t i = 0; i < orderRead; ++i) {
					a_out->order[i] = pairs[i * 2];
				}
				a_out->current = VatsTargetRules::CurrentTarget(*reinterpret_cast<const std::uint32_t*>(a_object + VatsTargetRules::MENU_CURRENT),
					std::span<const std::uint32_t>(a_out->order.data(), orderRead), a_out->read);
				return true;
			} __except (1) {
				a_out->read = 0;
				return false;
			}
		}

		// The potential target list, copied the same way (its handles are resolved after).
		struct PotentialSnapshot
		{
			std::uint32_t                                       size = 0;
			std::uint32_t                                       read = 0;
			std::array<std::uint32_t, VatsTargetRules::LISTED> handles{};
			std::array<float, VatsTargetRules::LISTED>         distances{};
		};

		bool SnapshotPotential(const PotentialList* a_list, PotentialSnapshot* a_out)
		{
			__try {
				a_out->size = a_list->size;
				a_out->read = VatsTargetRules::Readable(a_list->data != nullptr, a_list->size, a_list->capacity, VatsTargetRules::LISTED);
				for (std::uint32_t i = 0; i < a_out->read; ++i) {
					a_out->handles[i] = a_list->data[i].handle;
					a_out->distances[i] = a_list->data[i].distance;
				}
				return true;
			} __except (1) {
				a_out->read = 0;
				return false;
			}
		}

		using IsValidTargetFn = bool (*)(const RE::ActorHandle*, bool);
		IsValidTargetFn originalIsValidTarget = nullptr;

		// The VATS menu's code asks from whichever thread runs the menu: nothing here may throw, and only Puppets' lock
		// is taken (InertShots asks it from the engine's threads too).
		std::atomic<bool>          installed{ false };
		std::atomic<bool>          skipFriends{ true };
		std::atomic<bool>          skipCompanions{ true };
		std::atomic<std::uint32_t> skipped{ 0 };
		std::atomic<std::uint32_t> skippedCompanions{ 0 };
		std::atomic<std::uint32_t> logged{ 0 };
		std::atomic<std::uint32_t> loggedCompanions{ 0 };
		constexpr std::uint32_t    LOGGED = 3;  // the first few skips of each kind are logged, the rest only counted

		// The friends' companions as the main thread last found them (Frame), for the hook on any thread.
		std::mutex                                 companionsLock;
		std::vector<VatsTargetRules::Companion>    companions;
		std::chrono::steady_clock::time_point      lastLook{};        // main thread only (Frame)
		std::atomic<bool>                          lookNow{ false };  // the setting changed: Frame looks again at once

		// What the rules need of the actor VATS asks about: whether it is a stand-in, or a friend's companion, and hostile.
		VatsTargetRules::Target TargetOf(RE::Actor* a_actor, const VatsTargetRules::Skips& a_skips)
		{
			VatsTargetRules::Target target;
			target.standIn = Puppets::IsPuppet(a_actor);
			if (!target.standIn && a_skips.friendsCompanions) {
				std::scoped_lock l{ companionsLock };
				if (const auto companion = VatsTargetRules::Find(companions, a_actor->GetFormID())) {
					target.friendsCompanion = true;
					target.hostile = companion->hostile;
				}
			}
			return target;
		}

		bool IsValidTargetHook(const RE::ActorHandle* a_handle, bool a_drawn)
		{
			const VatsTargetRules::Skips skips{ skipFriends.load(std::memory_order_relaxed), skipCompanions.load(std::memory_order_relaxed) };
			if ((skips.friends || skips.friendsCompanions) && a_handle && *a_handle) {
				const auto actor = a_handle->get();
				const auto target = actor ? TargetOf(actor.get(), skips) : VatsTargetRules::Target{};
				if (actor && VatsTargetRules::Judge(skips, target) == VatsTargetRules::Verdict::kSkip) {
					if (target.standIn) {
						skipped.fetch_add(1, std::memory_order_relaxed);
						if (logged.fetch_add(1, std::memory_order_relaxed) < LOGGED) {
							REX::INFO("VatsTargets: {:08X}, a friend's stand-in, is no VATS target (bVatsSkipsFriends)", actor->GetFormID());
						}
					} else {
						skippedCompanions.fetch_add(1, std::memory_order_relaxed);
						if (loggedCompanions.fetch_add(1, std::memory_order_relaxed) < LOGGED) {
							REX::INFO("VatsTargets: {:08X}, a friend's companion, is no VATS target (bVatsSkipsFriendsCompanions)", actor->GetFormID());
						}
					}
					return false;
				}
			}
			return originalIsValidTarget(a_handle, a_drawn);
		}
	}

	bool Install()
	{
		if (installed) {
			return true;
		}
		skipFriends = Config::Get().vatsSkipsFriends;
		skipCompanions = Config::Get().vatsSkipsFriendsCompanions;
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("VatsTargets: no room for the hook ({} bytes free); VATS can pick friends' stand-ins", trampoline.free_size());
			return false;
		}
		constexpr auto                                                count = VatsTargetRules::SITES.size();
		std::array<std::uintptr_t, count>                             at{};
		std::array<std::array<std::uint8_t, 5>, count>                bytes{};
		for (std::size_t i = 0; i < count; ++i) {
			at[i] = HookChain::Site(SITE_FUNCTIONS[i]->id(), VatsTargetRules::SITES[i].offset, IS_VALID_TARGET.address());
			std::memcpy(bytes[i].data(), reinterpret_cast<const void*>(at[i]), bytes[i].size());
		}
		// Each call may hold another plugin's hook of the function instead. When every one holds that same hook, ours goes in
		// front of it at each and calls it (the calls share one original).
		std::array<HookChain::Found, std::tuple_size_v<decltype(at)>> found{};
		for (std::size_t i = 0; i < found.size(); ++i) {
			found[i] = HookChain::AtCall(at[i], IS_VALID_TARGET.address());
		}
		const auto sites = VatsTargetRules::Check(bytes, at, IS_VALID_TARGET.address());
		if (!HookChain::Common(found)) {
			REX::WARN("VatsTargets: {} of the {} calls to VATS's target check are not where 1.11.240 has them (another plugin's patch?); none patched, so VATS can pick friends' stand-ins",
				sites.total - sites.calling, sites.total);
			return false;
		}
		for (const auto& one : found) {
			HookChain::Note(one, "VatsTargets: a call of VATS's target check");
		}
		for (const auto site : at) {
			// The same function at each site: the first patch's answer is the original.
			const auto original = trampoline.write_call<5>(site, &IsValidTargetHook);
			if (!originalIsValidTarget) {
				originalIsValidTarget = reinterpret_cast<IsValidTargetFn>(original);
			}
		}
		installed = true;
		REX::INFO("VatsTargets: VATS's target check (+{:X}, {} calls) leaves friends' stand-ins out while bVatsSkipsFriends is on (now {}) and friends' companions while bVatsSkipsFriendsCompanions is (now {})",
			IS_VALID_TARGET.offset(), count, skipFriends.load() ? "on" : "off", skipCompanions.load() ? "on" : "off");
		return true;
	}

	void Frame(bool a_inSession)
	{
		if (!installed) {
			return;
		}
		const auto now = std::chrono::steady_clock::now();
		if (!a_inSession) {
			// The session ended: nobody's companion is a friend's. Each frame, not only the first out of one: a list left
			// behind would keep those NPCs out of VATS in a game played alone.
			lastLook = {};
			std::scoped_lock l{ companionsLock };
			companions.clear();
			return;
		}
		if (!lookNow.exchange(false, std::memory_order_relaxed) && now - lastLook < std::chrono::milliseconds(VatsTargetRules::COMPANION_LOOK_MS)) {
			return;
		}
		lastLook = now;
		std::vector<VatsTargetRules::Companion> found;
		if (skipCompanions.load(std::memory_order_relaxed)) {
			const auto player = RE::PlayerCharacter::GetSingleton();
			// A companion a friend's game made at run time (a built robot) is in no list of the server's: our copy of it is.
			auto ids = Companions::FriendsCompanions();
			ids.append_range(Spawns::CompanionCopies());
			for (const auto id : ids) {
				// The engine is asked only of one that is here (deleted, disabled or with no 3D, VATS can't list it anyway): a
				// friend's companion held while they are away can be in any cell, unloaded.
				const auto actor = SaveGuard::LookUp<RE::Actor>(id);
				const bool here = actor && !actor->IsDeleted() && !actor->IsDisabled() && actor->Get3D();
				found.push_back({ id, here && player && actor->GetHostileToActor(player) });
			}
		}
		std::scoped_lock l{ companionsLock };
		companions = std::move(found);
	}

	void SetSkipFriends(bool a_skip)
	{
		skipFriends = a_skip;
	}

	void SetSkipFriendsCompanions(bool a_skip)
	{
		skipCompanions = a_skip;
		lookNow = true;  // looked again next frame (Frame owns lastLook)
	}

	std::string Describe()
	{
		std::size_t known = 0;
		{
			std::scoped_lock l{ companionsLock };
			known = companions.size();
		}
		return std::format("vatsSkip={} vatsFriendsSkipped={} vatsSkipCompanions={} vatsCompanionsSkipped={} vatsFriendsCompanions={}", installed ? (skipFriends ? "on" : "off") : "unhooked",
			skipped.load(std::memory_order_relaxed), installed ? (skipCompanions ? "on" : "off") : "unhooked", skippedCompanions.load(std::memory_order_relaxed), known);
	}

	std::string DescribeTargets(const RE::IMenu* a_vatsMenu)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto rowOf = [&](RE::TESObjectREFR* a_ref, std::uint32_t a_id, float a_distance) {
			VatsTargetRules::Row row{ .id = a_ref ? a_ref->GetFormID() : a_id, .distance = a_distance };
			if (const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr) {
				if (Puppets::IsPuppet(actor)) {
					row.kind = VatsTargetRules::Kind::kFriend;
				} else if (Companions::FollowsFriend(actor->GetFormID()) || std::ranges::contains(Spawns::CompanionCopies(), actor->GetFormID())) {
					row.kind = VatsTargetRules::Kind::kFriendsCompanion;
				}
			}
			return row;
		};

		// The menu's own targets, while VATS is open (what it shows and cycles through; the hook's word is already in it).
		std::optional<std::uint32_t>       menuCount;
		std::vector<VatsTargetRules::Row> menuRows;
		if (IsVtable(a_vatsMenu, RE::VTABLE::VATSMenu[0])) {
			const auto object = *reinterpret_cast<const std::byte* const*>(reinterpret_cast<const std::byte*>(a_vatsMenu) + VatsTargetRules::MENU_OBJECT);
			MenuSnapshot snapshot;
			if (IsVtable(object, RE::VTABLE::VATSMenuPrivate__VatsMenuObj[0]) && SnapshotMenu(object, &snapshot)) {
				menuCount = snapshot.size;
				for (std::uint32_t i = 0; i < snapshot.read; ++i) {
					const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(snapshot.ids[i]);
					auto       row = rowOf(ref, snapshot.ids[i], ref && player ? ref->data.location.GetDistance(player->data.location) : 0.0f);
					row.current = i == snapshot.current;
					menuRows.push_back(row);
				}
			}
		}

		// The potential target list: the gather's scratch, empty between frames (VatsTargetRules.h), kept for what it shows.
		PotentialSnapshot potential;
		SnapshotPotential(reinterpret_cast<const PotentialList*>(POTENTIAL_TARGETS.address()), &potential);
		std::vector<VatsTargetRules::Row> potentialRows;
		for (std::uint32_t i = 0; i < potential.read; ++i) {
			const auto handle = reinterpret_cast<const RE::ObjectRefHandle*>(&potential.handles[i]);
			const auto ref = handle->get();
			potentialRows.push_back(rowOf(ref.get(), 0, potential.distances[i]));
		}

		std::vector<VatsTargetRules::Companion> known;
		{
			std::scoped_lock l{ companionsLock };
			known = companions;
		}
		return std::format("{} | {} | {} | {}", Describe(), VatsTargetRules::ListText("menu targets", menuCount, menuRows),
			VatsTargetRules::ListText("potential targets", potential.size, potentialRows), VatsTargetRules::CompanionsText(known));
	}
}
