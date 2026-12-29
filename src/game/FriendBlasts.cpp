#include "game/FriendBlasts.h"

#include "game/FriendBlast.h"
#include "game/GameClock.h"
#include "game/NpcSync.h"
#include "game/HookChain.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <format>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

namespace FriendBlasts
{
	namespace
	{
		// 1.11.240, by Address Library ID (FriendBlasts.h: what each is).
		constexpr REL::ID     EXPLOSION_UPDATE{ 2236666 };  // the explosion's live update (+E287D0)
		constexpr std::size_t TARGETS_CALL = 0x15E8;         // ... its one call of ProcessTargets
		constexpr REL::ID     PROCESS_TARGETS{ 2236664 };   // Explosion::ProcessTargets (+E27B70), (Explosion*)
		constexpr REL::ID     HAZARD_UPDATE{ 2236802 };     // Hazard's update (+E34960)
		constexpr REL::ID     HAZARD_APPLY{ 2236821 };      // the same at once (+E35890)
		constexpr REL::ID     HAZARD_NPCS{ 2236825 };       // a hazard's spell on the high-process actors (+E35BD0), (ProcessLists*, HazardTargets*)
		constexpr REL::ID     HAZARD_PLAYER{ 2236830 };     // ... on our player (+E35F40), (HazardTargets*, ActorHandle*)
		constexpr std::size_t UPDATE_NPCS_CALL = 0x2EB;
		constexpr std::size_t UPDATE_PLAYER_CALL = 0x2FC;
		constexpr std::size_t APPLY_NPCS_CALL = 0x135;
		constexpr std::size_t APPLY_PLAYER_CALL = 0x146;
		constexpr std::size_t CALL_STUB = 14;  // what a write_call<5> takes of the trampoline
		constexpr std::uint32_t LOGGED = 5;

		// What the hooks rely on inside the functions they wrap, as 1.11.240 has it: ProcessTargets passes by a target
		// whose processed bit is set (mov eax,[r12+4]; shr eax,2; test al,1; jne: at +0x10B), and the NPCs' function reads
		// no more of ProcessLists than the high-process list's data (+40) and count (+50) (cmp [rcx+50h],r12d at +0x1C;
		// mov rax,[r15+40h] at +0x60; cmp ebp,[r15+50h] at +0x247).
		struct Expected
		{
			const REL::ID*                 function;
			std::size_t                    at;
			std::array<std::uint8_t, 12>   bytes;
			std::size_t                    size;
		};
		constexpr std::array<Expected, 4> EXPECTED{ {
			{ &PROCESS_TARGETS, 0x10B, { 0x41, 0x8B, 0x44, 0x24, 0x04, 0xC1, 0xE8, 0x02, 0xA8, 0x01, 0x0F, 0x85 }, 12 },
			{ &HAZARD_NPCS, 0x1C, { 0x44, 0x39, 0x61, 0x50 }, 4 },
			{ &HAZARD_NPCS, 0x60, { 0x49, 0x8B, 0x47, 0x40 }, 4 },
			{ &HAZARD_NPCS, 0x247, { 0x41, 0x3B, 0x6F, 0x50 }, 4 },
		} };

		// What a hazard's update hands both functions, on its stack.
		struct HazardTargets
		{
			RE::Actor*  owner;  // the hazard's owner, resolved (null: nobody's)
			RE::Hazard* hazard;
			float       radius;
			float       radiusSquared;
		};
		static_assert(offsetof(HazardTargets, hazard) == 0x8 && offsetof(HazardTargets, radius) == 0x10);

		// What the NPCs' function reads of ProcessLists (above): handed this instead, the list without our companions.
		struct HighActors
		{
			std::array<std::byte, 0x40> unread{};
			const RE::ActorHandle*      data = nullptr;
			std::uint32_t               capacity = 0;
			std::uint32_t               padding = 0;
			std::uint32_t               count = 0;
		};
		static_assert(offsetof(HighActors, data) == 0x40 && offsetof(HighActors, count) == 0x50);
		static_assert(offsetof(RE::ProcessLists, highActorHandles) == 0x40);
		static_assert(sizeof(RE::ActorHandle) == sizeof(std::uint32_t) && sizeof(RE::ObjectRefHandle) == sizeof(std::uint32_t));

		using TargetsFn = void (*)(RE::Explosion*);
		using NpcsFn = void (*)(void*, HazardTargets*);
		using PlayerFn = bool (*)(HazardTargets*, RE::ActorHandle*);
		TargetsFn originalTargets = nullptr;
		NpcsFn    originalNpcs = nullptr;
		PlayerFn  originalPlayer = nullptr;

		std::atomic<bool> targetsIn{ false };
		std::atomic<bool> hazardsIn{ false };

		// The explosions' and hazards' updates may run off the main thread: the book is behind a lock, and kept (its
		// size) lets every other explosion and hazard by without it.
		std::mutex                 lock;
		FriendBlast::Book          book;
		std::atomic<std::size_t>   kept{ 0 };
		std::atomic<std::uint32_t> setOff{ 0 };
		std::atomic<std::uint32_t> blastsSpared{ 0 };      // our player's or a companion's share of a friend's blast, kept from them
		std::atomic<std::uint32_t> blastsTaken{ 0 };       // ... taken, with friendly fire on: a friend's hit on us
		std::atomic<std::uint32_t> firesSpared{ 0 };       // a tick of a friend's hazard that passed our player by
		std::atomic<std::uint32_t> companionFires{ 0 };    // ... that passed our companions by
		std::atomic<std::uint32_t> leftoversFound{ 0 };    // what a friend's blast left, found by where and when it began

		using Clock = FriendBlast::Clock;
		using FriendBlast::Kind;
		using FriendBlast::Target;

		std::uint32_t HandleOf(RE::TESObjectREFR* a_ref)
		{
			return a_ref ? a_ref->GetHandle().get_handle() : 0u;
		}

		std::uint32_t BaseOf(const RE::TESObjectREFR* a_ref)
		{
			const auto base = a_ref->GetObjectReference();
			return base ? base->GetFormID() : 0u;
		}

		std::uint32_t SpaceOf(const RE::TESObjectREFR* a_ref)
		{
			const auto cell = a_ref->GetParentCell();
			if (!cell) {
				return 0;
			}
			return cell->IsInterior() ? cell->GetFormID() : (cell->worldSpace ? cell->worldSpace->GetFormID() : 0u);
		}

		RE::NiPointer<RE::TESObjectREFR> Resolve(std::uint32_t a_handle)
		{
			RE::ObjectRefHandle handle;
			std::memcpy(static_cast<void*>(&handle), &a_handle, sizeof(a_handle));
			return handle.get();
		}

		float ReachOf(RE::Explosion* a_explosion)
		{
			float radius = a_explosion->outerRadius;
			if (!std::isfinite(radius) || radius <= 0.0f) {
				const auto base = a_explosion->GetObjectReference();
				const auto record = base && base->Is(RE::ENUM_FORM_ID::kEXPL) ? base->As<RE::BGSExplosion>() : nullptr;
				radius = record ? record->data.outerRadius : 0.0f;
			}
			return (std::isfinite(radius) && radius > 0.0f ? radius : 0.0f) + FriendBlast::MARGIN;
		}

		std::uint32_t Remember(RE::TESObjectREFR* a_ref, std::uint32_t a_player, Kind a_kind, float a_reach, Clock::time_point a_now)
		{
			const auto& at = a_ref->data.location;
			const FriendBlast::Entry entry{ .handle = HandleOf(a_ref), .base = BaseOf(a_ref), .player = a_player, .kind = a_kind, .at = a_now,
				.space = SpaceOf(a_ref), .x = at.x, .y = at.y, .z = at.z, .reach = a_reach };
			std::scoped_lock l{ lock };
			book.Prune(a_now);
			book.Add(entry);
			kept.store(book.Size(), std::memory_order_relaxed);
			return a_player;
		}

		// What a friend's explosion placed as it began (its record's placed object): theirs too.
		void RememberPlaced(RE::Explosion* a_explosion, std::uint32_t a_player, Clock::time_point a_now)
		{
			const auto placed = a_explosion->createdRef.get();
			if (!placed) {
				return;
			}
			if (const auto hazard = RE::fallout_cast<RE::Hazard*>(placed.get())) {
				Remember(hazard, a_player, Kind::kHazard, 0.0f, a_now);
			} else if (const auto explosion = RE::fallout_cast<RE::Explosion*>(placed.get())) {
				Remember(explosion, a_player, Kind::kExplosion, ReachOf(explosion), a_now);
			}
		}

		// Whose explosion placed a_handle, by the explosions written down (the placed object's handle each holds): a friend's
		// player, 0 for one set off here for nobody's (an NPC's Molotov a friend's game reported), none when no explosion
		// written down placed it.
		std::optional<std::uint32_t> PlacedBy(std::uint32_t a_handle, Clock::time_point a_now)
		{
			std::vector<FriendBlast::Entry> explosions;
			{
				std::scoped_lock l{ lock };
				explosions = book.Explosions(a_now);
			}
			for (auto it = explosions.rbegin(); it != explosions.rend(); ++it) {
				const auto parent = Resolve(it->handle);
				const auto explosion = parent ? RE::fallout_cast<RE::Explosion*>(parent.get()) : nullptr;
				if (explosion && explosion->createdRef && explosion->createdRef.get_handle() == a_handle) {
					return it->player;
				}
			}
			return std::nullopt;
		}

		std::optional<std::uint32_t> Known(std::uint32_t a_handle, std::uint32_t a_base, Clock::time_point a_now)
		{
			std::scoped_lock l{ lock };
			return book.Of(a_handle, a_base, a_now);
		}

		std::uint32_t Beside(std::uint32_t a_base, const RE::TESObjectREFR* a_ref, Clock::time_point a_now, Clock::duration a_within)
		{
			const auto& at = a_ref->data.location;
			std::scoped_lock l{ lock };
			return book.Near(a_base, SpaceOf(a_ref), at.x, at.y, at.z, a_now, a_within);
		}

		// Whose explosion this is: one ApplyExplosion set off for a friend, one such placed, or a piece of one (a chain's next
		// blast: the same record, nobody's, beside it as it starts). 0: nobody's. One that is no friend's (our player's own,
		// an NPC's, a trap's) is written down as nobody's: a fire it leaves, or a piece of it, beside a friend's blast is then
		// nobody's too, so our own Molotov or mini nuke burns us as it always did.
		std::uint32_t FriendOfExplosion(RE::Explosion* a_explosion, Clock::time_point a_now)
		{
			const auto handle = HandleOf(a_explosion);
			const auto base = BaseOf(a_explosion);
			if (const auto known = Known(handle, base, a_now)) {
				return *known;
			}
			std::uint32_t from = 0;
			if (FriendBlast::MayBePiece(static_cast<bool>(a_explosion->owner), a_explosion->GetFormID())) {
				const auto placed = PlacedBy(handle, a_now);
				from = placed ? *placed : Beside(base, a_explosion, a_now, FriendBlast::FRESH);
			}
			if (from != 0) {
				++leftoversFound;
			}
			Remember(a_explosion, from, Kind::kExplosion, ReachOf(a_explosion), a_now);
			return from;
		}

		// Whose hazard this is: one a friend's explosion placed, or a fire its impact left (nobody's, made here, young,
		// beside a friend's blast of the last seconds). 0: nobody's we know.
		std::uint32_t FriendOfHazard(RE::Hazard* a_hazard, Clock::time_point a_now)
		{
			const auto handle = HandleOf(a_hazard);
			if (const auto known = Known(handle, BaseOf(a_hazard), a_now)) {
				return *known;
			}
			const float age = a_hazard->age;
			if (!FriendBlast::MayBeLeftover(static_cast<bool>(a_hazard->ownerActor), a_hazard->GetFormID(), age)) {
				return 0;
			}
			const auto placed = PlacedBy(handle, a_now);
			const auto lived = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(age));
			const auto from = placed ? *placed : Beside(0, a_hazard, a_now, Clock::duration{ FriendBlast::FRESH } + lived);
			if (from != 0) {
				++leftoversFound;
				Remember(a_hazard, from, Kind::kHazard, 0.0f, a_now);
			}
			return from;
		}

		Target TargetOf(RE::Actor* a_actor)
		{
			if (a_actor->IsPlayerRef()) {
				return Target::kOurPlayer;
			}
			return NpcSync::IsOurCompanion(a_actor) ? Target::kOurCompanion : Target::kAnyoneElse;
		}

		// Our player and our companions among a friend's explosion's targets: told it has dealt its blow on them already, with
		// friendly fire off; counted as the friend's hit, with it on.
		void Shelter(RE::Explosion* a_explosion, std::uint32_t a_friend)
		{
			const bool friendlyFire = WorldSync::FriendlyFire();
			for (const auto target : a_explosion->targetList) {
				if (!target || target->flags.all(RE::Explosion::ExplosionTarget::Flags::kProcessed)) {
					continue;
				}
				const auto ref = target->ref.get();
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (!actor) {
					continue;
				}
				const auto who = TargetOf(actor);
				const auto what = who == Target::kOurPlayer ? "our player" : "our companion";
				if (FriendBlast::Spares(a_friend, friendlyFire, who)) {
					target->flags.set(RE::Explosion::ExplosionTarget::Flags::kProcessed, RE::Explosion::ExplosionTarget::Flags::kProcessedLimbs);
					const auto count = ++blastsSpared;
					if (count <= LOGGED) {
						REX::INFO("FriendBlasts: player {}'s explosion {:08X} passes {} ({:08X}) by: friendly fire is off{}", a_friend, BaseOf(a_explosion), what,
							actor->GetFormID(), count == LOGGED ? " (the last one logged; net status counts them)" : "");
					}
				} else if (FriendBlast::Credited(a_friend, friendlyFire, who)) {
					const auto count = ++blastsTaken;
					if (count <= LOGGED) {
						REX::INFO("FriendBlasts: player {}'s explosion {:08X} hits {} ({:08X}), friendly fire on: their hit, dealt here alone{}", a_friend,
							BaseOf(a_explosion), what, actor->GetFormID(), count == LOGGED ? " (the last one logged; net status counts them)" : "");
					}
				}
			}
		}

		void TargetsHook(RE::Explosion* a_explosion)
		{
			// Every explosion is asked about, not only while a friend's is written down: our own and an NPC's are written
			// down as nobody's (FriendOfExplosion), ready for a friend's blast that lands beside them after.
			if (a_explosion) {
				const auto now = GameClock::Now();
				if (const auto from = FriendOfExplosion(a_explosion, now)) {
					Shelter(a_explosion, from);
					RememberPlaced(a_explosion, from, now);
				}
			}
			originalTargets(a_explosion);
		}

		// The friend whose hazard this tick is, when it is to pass our player and our companions by (friendly fire off).
		std::uint32_t Sparing(HazardTargets* a_targets, Clock::time_point a_now)
		{
			if (!a_targets || !a_targets->hazard || kept.load(std::memory_order_relaxed) == 0 || WorldSync::FriendlyFire()) {
				return 0;
			}
			return FriendOfHazard(a_targets->hazard, a_now);
		}

		bool PlayerHook(HazardTargets* a_targets, RE::ActorHandle* a_player)
		{
			const auto from = Sparing(a_targets, GameClock::Now());
			if (FriendBlast::Spares(from, false, Target::kOurPlayer)) {
				const auto count = ++firesSpared;
				if (count <= LOGGED) {
					REX::INFO("FriendBlasts: player {}'s hazard {:08X} (age {:.1f} s) passes our player by: friendly fire is off{}", from, BaseOf(a_targets->hazard),
						a_targets->hazard->age, count == LOGGED ? " (the last one logged; net status counts them)" : "");
				}
				return true;
			}
			return originalPlayer(a_targets, a_player);
		}

		void NpcsHook(void* a_lists, HazardTargets* a_targets)
		{
			const auto from = a_lists ? Sparing(a_targets, GameClock::Now()) : 0u;
			if (FriendBlast::Spares(from, false, Target::kOurCompanion)) {
				const auto                          lists = static_cast<RE::ProcessLists*>(a_lists);
				// Its own list each call, not one a thread shares: nothing the original calls can reuse it under it.
				std::vector<RE::ActorHandle> others;
				others.reserve(lists->highActorHandles.size());
				bool left = false;
				for (const auto& handle : lists->highActorHandles) {
					const auto actor = handle.get();
					if (actor && NpcSync::IsOurCompanion(actor.get())) {
						left = true;
						continue;
					}
					others.push_back(handle);
				}
				if (left) {
					HighActors view;
					view.data = others.data();
					view.capacity = static_cast<std::uint32_t>(others.size());
					view.count = static_cast<std::uint32_t>(others.size());
					const auto count = ++companionFires;
					if (count <= LOGGED) {
						REX::INFO("FriendBlasts: player {}'s hazard {:08X} passes our companions by: friendly fire is off{}", from, BaseOf(a_targets->hazard),
							count == LOGGED ? " (the last one logged; net status counts them)" : "");
					}
					originalNpcs(&view, a_targets);
					return;
				}
			}
			originalNpcs(a_lists, a_targets);
		}

		std::uintptr_t Site(const REL::ID& a_function, std::size_t a_call, const REL::ID& a_target)
		{
			return HookChain::Site(a_function.id(), a_call, a_target.address());
		}

		// The calls of one function share a hook and so one original. They go in only if they reach the same function, the
		// game's or one plugin's hook of it (ours then goes in front of it and calls it).
		std::optional<std::uintptr_t> Calls(std::span<const std::uintptr_t> a_sites, const REL::ID& a_target, std::string_view a_what)
		{
			// Every site passed is written by the caller, so every one is judged. More sites than this holds are refused
			// rather than half judged.
			std::array<HookChain::Found, 2> found{};
			if (a_sites.empty() || a_sites.size() > found.size()) {
				return std::nullopt;
			}
			for (std::size_t i = 0; i < a_sites.size(); ++i) {
				found[i] = HookChain::AtCall(a_sites[i], a_target.address());
			}
			const auto common = HookChain::Common(std::span{ found.data(), a_sites.size() });
			if (common) {
				for (std::size_t i = 0; i < a_sites.size(); ++i) {
					HookChain::Note(found[i], a_what);
				}
			}
			return common;
		}

		bool Reads(const Expected& a_expected)
		{
			const auto at = reinterpret_cast<const std::uint8_t*>(a_expected.function->address() + a_expected.at);
			return std::equal(a_expected.bytes.begin(), a_expected.bytes.begin() + a_expected.size, at);
		}
	}

	bool Install()
	{
		if (targetsIn && hazardsIn) {
			return true;
		}
		const auto targetsSite = Site(EXPLOSION_UPDATE, TARGETS_CALL, PROCESS_TARGETS);
		const std::array npcSites{ Site(HAZARD_UPDATE, UPDATE_NPCS_CALL, HAZARD_NPCS), Site(HAZARD_APPLY, APPLY_NPCS_CALL, HAZARD_NPCS) };
		const std::array playerSites{ Site(HAZARD_UPDATE, UPDATE_PLAYER_CALL, HAZARD_PLAYER), Site(HAZARD_APPLY, APPLY_PLAYER_CALL, HAZARD_PLAYER) };
		const bool targetsOk = targetsIn || (Calls(std::span{ &targetsSite, 1 }, PROCESS_TARGETS, "FriendBlasts: the explosion's ProcessTargets") && Reads(EXPECTED[0]));
		const bool hazardsOk = hazardsIn || (Calls(npcSites, HAZARD_NPCS, "FriendBlasts: a hazard's spell on actors") &&
		                                        Calls(playerSites, HAZARD_PLAYER, "FriendBlasts: a hazard's spell on the player") &&
		                                        std::all_of(EXPECTED.begin() + 1, EXPECTED.end(), Reads));
		if (!targetsOk) {
			REX::WARN("FriendBlasts: the explosion's update doesn't call ProcessTargets as 1.11.240 does (another plugin's patch?); a friend's explosion hurts our player with friendly fire off too");
		}
		if (!hazardsOk) {
			REX::WARN("FriendBlasts: a hazard doesn't apply its spell as 1.11.240 does (another plugin's patch?); the fire a friend's explosion leaves hurts our player with friendly fire off too");
		}
		auto& trampoline = REL::GetTrampoline();
		const std::size_t needed = (targetsOk && !targetsIn ? CALL_STUB : 0) + (hazardsOk && !hazardsIn ? 2 * CALL_STUB : 0);
		if (trampoline.free_size() < needed) {
			REX::WARN("FriendBlasts: no room for the hooks ({} bytes free, {} needed); a friend's explosion hurts our player with friendly fire off too", trampoline.free_size(), needed);
			return false;
		}
		if (targetsOk && !targetsIn) {
			originalTargets = reinterpret_cast<TargetsFn>(trampoline.write_call<5>(targetsSite, &TargetsHook));
			targetsIn = true;
			REX::INFO("FriendBlasts: a friend's explosion passes our player and our companions by with friendly fire off (+{:X}+{:X})", EXPLOSION_UPDATE.offset(), TARGETS_CALL);
		}
		if (hazardsOk && !hazardsIn) {
			// The two calls of each function share one stub (the same hook): the original kept from either is the other's too.
			for (const auto site : npcSites) {
				originalNpcs = reinterpret_cast<NpcsFn>(trampoline.write_call<5>(site, &NpcsHook));
			}
			for (const auto site : playerSites) {
				originalPlayer = reinterpret_cast<PlayerFn>(trampoline.write_call<5>(site, &PlayerHook));
			}
			hazardsIn = true;
			REX::INFO("FriendBlasts: what a friend's explosion leaves burning passes our player and our companions by with friendly fire off (+{:X}, +{:X})", HAZARD_UPDATE.offset(),
				HAZARD_APPLY.offset());
		}
		return targetsIn && hazardsIn;
	}

	void OnSetOff(RE::TESObjectREFR* a_explosion, std::uint32_t a_player, float a_radius)
	{
		if (!a_explosion || (!targetsIn && !hazardsIn)) {
			return;
		}
		const auto now = GameClock::Now();
		Remember(a_explosion, a_player, Kind::kExplosion, (std::isfinite(a_radius) && a_radius > 0.0f ? a_radius : 0.0f) + FriendBlast::MARGIN, now);
		if (const auto explosion = RE::fallout_cast<RE::Explosion*>(a_explosion)) {
			RememberPlaced(explosion, a_player, now);
		}
		if (a_player != 0) {
			++setOff;
		}
	}

	void Clear()
	{
		std::scoped_lock l{ lock };
		book.Clear();
		kept.store(0, std::memory_order_relaxed);
	}

	std::string Describe()
	{
		return std::format("friendBlasts={}{} friendBlastsKept={} friendBlastsSetOff={} friendBlastsSpared={} friendBlastsTaken={} friendFiresSpared={} friendFiresSparedCompanions={} friendLeftovers={}",
			targetsIn ? "on" : "off", hazardsIn ? "+fires" : "", kept.load(std::memory_order_relaxed), setOff.load(), blastsSpared.load(), blastsTaken.load(), firesSpared.load(),
			companionFires.load(), leftoversFound.load());
	}
}
