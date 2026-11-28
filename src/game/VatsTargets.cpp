#include "game/VatsTargets.h"

#include "Config.h"
#include "game/Companions.h"
#include "game/Puppets.h"
#include "game/VatsTargetRules.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <mutex>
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
			at[i] = SITE_FUNCTIONS[i]->address() + VatsTargetRules::SITES[i].offset;
			std::memcpy(bytes[i].data(), reinterpret_cast<const void*>(at[i]), bytes[i].size());
		}
		const auto sites = VatsTargetRules::Check(bytes, at, IS_VALID_TARGET.address());
		if (!sites.All()) {
			REX::WARN("VatsTargets: {} of the {} calls to VATS's target check are not where 1.11.240 has them (another plugin's patch?); none patched, so VATS can pick friends' stand-ins",
				sites.total - sites.calling, sites.total);
			return false;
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
			for (const auto id : Companions::FriendsCompanions()) {
				// The engine is asked only of one that is here (deleted, disabled or with no 3D, VATS can't list it anyway): a
				// friend's companion held while they are away can be in any cell, unloaded.
				const auto actor = RE::TESForm::GetFormByID<RE::Actor>(id);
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

	std::string DescribeTargets()
	{
		const auto list = reinterpret_cast<const PotentialList*>(POTENTIAL_TARGETS.address());
		std::string out = std::format("{} | potential targets {}:", Describe(), list->size);
		if (!list->data) {
			return out;
		}
		for (std::uint32_t i = 0; i < list->size && i < list->capacity && i < 64; ++i) {
			const auto& entry = list->data[i];
			const auto  handle = reinterpret_cast<const RE::ObjectRefHandle*>(&entry.handle);
			const auto  ref = handle->get();
			const auto  actor = ref ? ref->As<RE::Actor>() : nullptr;
			const char* what = "";
			if (actor && Puppets::IsPuppet(actor)) {
				what = "(friend)";
			} else if (actor && Companions::FollowsFriend(actor->GetFormID())) {
				what = "(friend's companion)";
			}
			out += std::format(" {:08X}@{:.0f}{}", ref ? ref->GetFormID() : 0, entry.distance, what);
		}
		// The friends' companions the hook leaves out, wherever they stand (none of them should be in the list above while
		// bVatsSkipsFriendsCompanions is on, unless hostile).
		std::scoped_lock l{ companionsLock };
		out += std::format(" | friends' companions {}:", companions.size());
		for (const auto& companion : companions) {
			out += std::format(" {:08X}{}", companion.id, companion.hostile ? "(hostile)" : "");
		}
		return out;
	}
}
