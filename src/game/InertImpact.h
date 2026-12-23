#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>

#include "game/TextureFlush.h"

// A friend's stand-in's plain bullet or beam (InertShot::IsPlainTrail, launched from an inert copy of its record so
// friends see it fly) never hits anyone: it passes through bodies as a projectile passes through its own shooter. Its
// damage was only zeroed (InertShots: projectile->damage = 0), and a 0-damage hit is a hit all the same: a TESHitEvent,
// and an NPC that flees, turns hostile or becomes shared, and a player whose hit counters move (WorldSync's
// puppetHits=). Kept free of the game so it can be tested; game/InertShots.cpp patches the engine.
//
// How a projectile hits (1.11.240, read from Fallout4.exe with the game folder's Fallout4.pdb): every impact a
// projectile is to make is first put to one function, Projectile::IsValidImpact(TESObjectREFR* collidee, CFilter,
// Projectile*, hknpBodyId) (ID 2237061, +E4DE70). It says no for a trigger volume, a small transparent layer the record
// doesn't collide with, the projectile's own shooter and the actor it rides, and a few more. A no is the engine's own
// "nothing was hit here": the cast's hit loop goes on to its next hit (the wall behind), the class's AddImpact returns
// -1 and adds nothing, so no ImpactData is made and Projectile::ProcessImpacts has no hit to hand the actor (the hit
// event, the reaction and the damage all come from there). Seven calls reach it and all are
// patched (SITES), each a call whose target is checked to be IsValidImpact before any is patched:
//   - the cast-hit loop (+E48C50, ID 2237022, the call at +0xCB8), which a beam's update (+E1E600) runs on the
//     all-hits collector its cast filled (as do a flame's, a grenade's and one more of Projectile's); a no skips that
//     hit (+E4F6C0 then sees whether it was a trap's trigger, as for any refused hit);
//   - Projectile::HandleHits (ID 2237063, +0x76C), the same loop for a moving projectile: Projectile::Move (+E4C410),
//     which a bullet's update calls, casts its shape along the step and hands the sorted hits to it;
//   - BeamProjectile::AddImpact (ID 2236559, +0x1E) and MissileProjectile::AddImpact (ID 2236887, +0x115), the classes
//     a beam and a bullet are (motion type beam, or missile/none), which ask again before adding the impact.
//   - FlameProjectile::AddImpact (ID 2236731, +0x6C), ConeProjectile::AddImpact (ID 2236607, +0x1E, the only one a cone
//     asks: its own HandleHits, +E21F10, goes straight to it) and GrenadeProjectile::AddImpact (ID 2236775, +0x28), for a
//     stand-in's gun that fires the engine's own record (ListsGun, below).
// An arrow (a railway spike, a syringe) goes through MissileProjectile::AddImpact: ArrowProjectile::AddImpact (+E1D0D0, ID
// 2236512) calls it first and leaves on a no, before the poison it carries is put on the actor.
//
// The ways around that were looked at: the copy's collision layer (BGSProjectileData::collisionLayer, read by
// Projectile::GetCollisionLayer) would take the beam's cast past the bodies too, but whether a layer exists that stops at
// walls and not at bodies depends on the game's collision matrix and mods; and dropping the hit event after the fact
// (WorldSync's HitWatcher) comes after the actor has already reacted. BeamProjectile's own "dealt damage" flag (+37E)
// clears an impact's collidee only for a continuous beam, after its first impact.
namespace InertImpact
{
	// 1.11.240: the function each call is in (Address Library ID) and the call's offset in it.
	struct Site
	{
		std::uint64_t  id = 0;
		std::uintptr_t offset = 0;
	};

	inline constexpr std::uint64_t IS_VALID_IMPACT = 2237061;  // +E4DE70
	inline constexpr std::size_t   CALL_STUB = 14;             // what a write_call<5> takes of the trampoline (the calls share it)
	inline constexpr std::array<Site, 7> SITES{ {
		{ 2237022, 0xCB8 },  // the cast-hit loop (+E48C50): the call at +E49908
		{ 2237063, 0x76C },  // Projectile::HandleHits (+E4E5D0): +E4ED3C
		{ 2236559, 0x1E },   // BeamProjectile::AddImpact (+E1FB50): +E1FB6E
		{ 2236887, 0x115 },  // MissileProjectile::AddImpact (+E3CBB0): +E3CCC5
		{ 2236731, 0x6C },   // FlameProjectile::AddImpact (+E30DE0): +E30E4C
		{ 2236607, 0x1E },   // ConeProjectile::AddImpact (+E21E80): +E21E9E
		{ 2236775, 0x28 },   // GrenadeProjectile::AddImpact (+E32A00): +E32A28
	} };

	// The call sites, checked before any is patched: how many call a_target where 1.11.240 does. All or none are
	// patched: a beam that passes through bodies on one path and hits them on another would be as bad as before and
	// harder to read.
	struct Sites
	{
		std::size_t calling = 0;
		std::size_t total = 0;

		[[nodiscard]] constexpr bool All() const { return total != 0 && calling == total; }
	};

	// a_bytes[i]: the five bytes at a_at[i].
	constexpr Sites Check(std::span<const std::array<std::uint8_t, 5>> a_bytes, std::span<const std::uintptr_t> a_at, std::uintptr_t a_target)
	{
		Sites sites;
		sites.total = a_at.size();
		if (a_bytes.size() != a_at.size()) {
			sites.total = 0;  // a caller's mistake: nothing is patched
			return sites;
		}
		for (std::size_t i = 0; i < a_at.size(); ++i) {
			if (TextureFlush::CallTarget(std::span<const std::uint8_t, 5>(a_bytes[i]), a_at[i]) == a_target) {
				++sites.calling;
			}
		}
		return sites;
	}

	// Whether an impact the engine found valid (a_valid) is refused: a stand-in's trail (a_trail: its projectile's base
	// is an inert copy of a plain record, Trails; the projectile itself is listed, Flying; or its gun's
	// shots pass whoever it reached, GunPasses) reaching an actor (a_actor: the collidee is one, alive or dead, ours, a friend's stand-in or a
	// mirrored NPC). It flies on through the body, as through its own shooter. Anything else is
	// the engine's as before, a trail's impact on a wall or a crate among them (no force, no damage: its look alone).
	constexpr bool Refused(bool a_valid, bool a_trail, bool a_actor)
	{
		return a_valid && a_trail && a_actor;
	}

	// The inert copies of plain records (a trail's base), asked of on every impact on an actor, on whatever thread the
	// engine runs the projectile's update: a fixed list that is only added to, read with no lock. The copies are never
	// freed (InertShots::CopyOf), so a pointer, once here, stays the copy's. Add is called under the copies' own lock
	// (one writer at a time); Contains from anywhere.
	template <std::size_t N>
	class Trails
	{
	public:
		// Whether a_copy was added (false: the list is full, or it is null). Once added, a second Add of it is a no.
		bool Add(const void* a_copy)
		{
			if (!a_copy || Contains(a_copy)) {
				return false;
			}
			const auto n = count_.load(std::memory_order_relaxed);
			if (n >= N) {
				return false;
			}
			slots_[n].store(a_copy, std::memory_order_relaxed);
			count_.store(n + 1, std::memory_order_release);  // the slot is seen before the count that covers it
			return true;
		}

		[[nodiscard]] bool Contains(const void* a_base) const
		{
			if (!a_base) {
				return false;
			}
			const auto n = count_.load(std::memory_order_acquire);
			for (std::size_t i = 0; i < n; ++i) {
				if (slots_[i].load(std::memory_order_relaxed) == a_base) {
					return true;
				}
			}
			return false;
		}

		[[nodiscard]] std::size_t Size() const { return count_.load(std::memory_order_acquire); }

	private:
		std::array<std::atomic<const void*>, N> slots_{};
		std::atomic<std::size_t>                count_{ 0 };
	};

	// Whether a stand-in's launch puts the projectile it made on the Flying list: a stand-in's (a_standIn) plain bullet or
	// beam (a_plainTrail: its own gun's record is InertShot::IsPlainTrail and goes off nowhere) that did not fly from an
	// inert copy of a plain record (a_trailCopy: its base is in Trails, so its impacts are refused already). That is the
	// launch hook's neutral launch (no copy to be had: the copies' room full, GitHub 554; the live list full; the engine
	// made nothing from the copy) and a launch made from the copy of a record that goes off (a friend's shot that named an
	// Explosive round, ShotAim::UsesSentRecord). Each is a projectile with its damage zeroed, and a 0-damage hit is a hit
	// all the same. A copy's plain shot is never listed: it must still hit (its owner's game reports what it hits), so the
	// record can't be the key; the projectile is. (A stand-in's launch left to the engine, unregistered between the hook's
	// two looks at it, is not listed: it is not kept, so nothing would take it off.)
	constexpr bool Lists(bool a_standIn, bool a_plainTrail, bool a_trailCopy)
	{
		return a_standIn && a_plainTrail && !a_trailCopy;
	}

	// A projectile as the Flying list knows it. The engine frees a projectile once it hits and hands its address and its
	// form id (FF...) straight to the next it makes, the same stand-in's next shot as often as not, so neither is a key on
	// its own; with its shooter's handle (the native value: an index and an age, which dies with the shooter's reference)
	// and its base, another projectile taken for a listed one can only be the same stand-in's shot of the same record:
	// another of its plain bullets or beams, which passes through bodies all the same.
	struct Flyer
	{
		const void*   projectile = nullptr;
		std::uint32_t id = 0;          // its form id
		std::uint32_t shooter = 0;     // its shooter's handle, native
		const void*   base = nullptr;  // the record it was made from

		friend bool operator==(const Flyer&, const Flyer&) = default;
	};

	// One listing on the Flying list (Add), to take that listing off (Forget) and no other: its slot and the serial it was
	// given there. A slot listed again since (the engine made the next shot with the gone one's address and form id before
	// the gone one was seen gone, a frame later) holds a newer serial, which a Forget of the old listing leaves listed.
	struct Listing
	{
		std::size_t   slot = 0;
		std::uint64_t serial = 0;  // 0: nothing was listed

		[[nodiscard]] explicit operator bool() const noexcept { return serial != 0; }
	};

	// The projectiles Lists says pass through bodies (Flyer: how one is known), from their launch until they are gone
	// (Forget: the engine deleted it, or it was ended) or a_life has passed (a missed Forget: the entry is then matched no
	// more, and its slot is free). Fixed room: with every slot still in its life, the oldest is overwritten (Add says so),
	// so the list never grows. Add, Forget and Clear take the list's own lock (launches come on several threads); Contains
	// takes none, as it is asked on whatever thread the engine runs a projectile's update: each slot is read whole or not
	// at all (a count per slot, odd while it is being written).
	template <std::size_t N>
	class Flying
	{
	public:
		using Ms = std::chrono::milliseconds;

		struct Added
		{
			Listing listing;               // what Forget takes off once the projectile is gone
			bool    evicted = false;       // whether one still in its life was overwritten for want of room (it hits again, 0 damage)
		};

		explicit Flying(Ms a_life) :
			life_(a_life)
		{}

		// Lists a_flyer as launched at a_now. A slot that holds the same Flyer is listed again: that one is gone, its
		// address and form id the engine's to give the next, and a_flyer is the next.
		Added Add(const Flyer& a_flyer, Ms a_now)
		{
			if (!a_flyer.projectile) {
				return {};
			}
			std::scoped_lock l{ lock_ };
			std::size_t      at = N;
			std::size_t      oldest = 0;
			for (std::size_t i = 0; i < N; ++i) {
				const auto& slot = slots_[i];
				if (Held(slot) == a_flyer) {
					at = i;
					break;
				}
				if (at == N && !Live(slot, a_now)) {
					at = i;
				}
				if (slot.until.load(std::memory_order_relaxed) < slots_[oldest].until.load(std::memory_order_relaxed)) {
					oldest = i;
				}
			}
			const bool evicted = at == N;
			const auto chosen = evicted ? oldest : at;
			serials_[chosen] = ++serial_;
			Write(slots_[chosen], a_flyer, a_now.count() + life_.count());
			return { .listing = { .slot = chosen, .serial = serials_[chosen] }, .evicted = evicted };
		}

		// Takes a_listing off the list: its projectile is gone. A slot listed again since (or cleared) is left be. Whether
		// a_listing was still there.
		bool Forget(Listing a_listing)
		{
			if (!a_listing || a_listing.slot >= N) {
				return false;
			}
			std::scoped_lock l{ lock_ };
			if (serials_[a_listing.slot] != a_listing.serial) {
				return false;
			}
			serials_[a_listing.slot] = 0;
			Write(slots_[a_listing.slot], {}, 0);
			return true;
		}

		// Everything off the list (a load frees every projectile).
		void Clear()
		{
			std::scoped_lock l{ lock_ };
			for (std::size_t i = 0; i < N; ++i) {
				serials_[i] = 0;
				if (slots_[i].projectile.load(std::memory_order_relaxed)) {
					Write(slots_[i], {}, 0);
				}
			}
		}

		// Whether a_flyer is listed and within its life at a_now. No lock.
		[[nodiscard]] bool Contains(const Flyer& a_flyer, Ms a_now) const
		{
			if (!a_flyer.projectile) {
				return false;
			}
			for (const auto& slot : slots_) {
				Entry entry;
				if (Read(slot, entry) && entry.flyer == a_flyer && a_now.count() <= entry.until) {
					return true;
				}
			}
			return false;
		}

		// How many are listed and within their life at a_now.
		[[nodiscard]] std::size_t Size(Ms a_now) const
		{
			std::size_t n = 0;
			for (const auto& slot : slots_) {
				Entry entry;
				n += Read(slot, entry) && entry.flyer.projectile && a_now.count() <= entry.until;
			}
			return n;
		}

	private:
		struct Slot
		{
			std::atomic<std::uint32_t> sequence{ 0 };  // odd while the slot is being written
			std::atomic<const void*>   projectile{ nullptr };
			std::atomic<std::uint32_t> id{ 0 };
			std::atomic<std::uint32_t> shooter{ 0 };
			std::atomic<const void*>   base{ nullptr };
			std::atomic<std::int64_t>  until{ 0 };  // ms, on the clock Add was given
		};

		struct Entry
		{
			Flyer        flyer;
			std::int64_t until = 0;
		};

		// Under lock_: what a slot holds.
		static Flyer Held(const Slot& a_slot)
		{
			return { .projectile = a_slot.projectile.load(std::memory_order_relaxed), .id = a_slot.id.load(std::memory_order_relaxed),
				.shooter = a_slot.shooter.load(std::memory_order_relaxed), .base = a_slot.base.load(std::memory_order_relaxed) };
		}

		// Under lock_: a slot that holds a projectile within its life.
		static bool Live(const Slot& a_slot, Ms a_now)
		{
			return a_slot.projectile.load(std::memory_order_relaxed) && a_now.count() <= a_slot.until.load(std::memory_order_relaxed);
		}

		// Under lock_: one writer at a time.
		static void Write(Slot& a_slot, const Flyer& a_flyer, std::int64_t a_until)
		{
			const auto s = a_slot.sequence.load(std::memory_order_relaxed);
			a_slot.sequence.store(s + 1, std::memory_order_relaxed);
			std::atomic_thread_fence(std::memory_order_release);
			a_slot.projectile.store(a_flyer.projectile, std::memory_order_relaxed);
			a_slot.id.store(a_flyer.id, std::memory_order_relaxed);
			a_slot.shooter.store(a_flyer.shooter, std::memory_order_relaxed);
			a_slot.base.store(a_flyer.base, std::memory_order_relaxed);
			a_slot.until.store(a_until, std::memory_order_relaxed);
			a_slot.sequence.store(s + 2, std::memory_order_release);
		}

		// The slot as one write left it; false when a write was under way every time it was read (taken as not listed).
		static bool Read(const Slot& a_slot, Entry& a_entry)
		{
			for (int tries = 0; tries < 4; ++tries) {
				const auto before = a_slot.sequence.load(std::memory_order_acquire);
				if (before & 1) {
					continue;
				}
				a_entry.flyer.projectile = a_slot.projectile.load(std::memory_order_relaxed);
				a_entry.flyer.id = a_slot.id.load(std::memory_order_relaxed);
				a_entry.flyer.shooter = a_slot.shooter.load(std::memory_order_relaxed);
				a_entry.flyer.base = a_slot.base.load(std::memory_order_relaxed);
				a_entry.until = a_slot.until.load(std::memory_order_relaxed);
				std::atomic_thread_fence(std::memory_order_acquire);
				if (a_slot.sequence.load(std::memory_order_relaxed) == before) {
					return true;
				}
			}
			return false;
		}

		Ms                             life_;
		std::array<Slot, N>            slots_{};
		std::array<std::uint64_t, N>   serials_{};  // under lock_: each slot's listing (0: none)
		std::uint64_t                  serial_ = 0;  // under lock_: the last given
		std::mutex                     lock_;
	};

	// A stand-in's gun that fires neither a plain bullet or beam nor anything that goes off flies the engine's own record
	// (AttackKind::Fire::kFired): a railway spike, a harpoon, a syringe, a flamer's or a cryolator's stream, a cone. Its hit does
	// no damage here (Puppets' zero damage multiplier), but that multiplier comes in only as the hit's data is made. The
	// projectile itself has damage, and Projectile::ProcessImpacts (+E44930, ID 2236980) asks no more than that before it puts
	// every on-hit effect of the gun on the actor.
	//
	// An NPC it reaches is hit, as before. What the effect takes off its health is refused at the target, and a freeze or a
	// stagger lands there (StandInEffects.h: the game that runs the NPC has to have it). Our player is passed through with friendly
	// fire off (GunPasses): nothing on that way asked whose shot it was, so a friend's fire burned us. With friendly fire on it
	// hits our player, whose burn is this game's alone to give: their game passes on the blow itself and nothing of its effect.
	//
	// Known by who fired it and its record (GunOf), put on a list of these (Flying, lock-free to ask) before the engine makes the
	// projectile, because a launch can settle a hit before it returns. Launched again, a gun is listed anew for GUN_LIFE, far
	// longer than a spike or a stream lives. Whether a launch is listed (ListsGun): a stand-in's (a_standIn) that is not
	// swapped for an inert one (a_swapped). A copy's never is: its shot must still hit, as a plain one of its must (Lists).
	inline constexpr std::chrono::milliseconds GUN_LIFE{ 60000 };
	inline constexpr std::size_t               MAX_GUNS = 64;  // a few guns for each friend

	constexpr bool ListsGun(bool a_standIn, bool a_swapped)
	{
		return a_standIn && !a_swapped;
	}

	// Whether a listed gun's shot passes through the actor it reached.
	constexpr bool GunPasses(bool a_listed, bool a_ourPlayer, bool a_friendlyFire)
	{
		return a_listed && a_ourPlayer && !a_friendlyFire;
	}

	// The shots of a gun as the list knows them: a_base fired by a_shooter (its handle, native). No handle, no gun.
	constexpr Flyer GunOf(std::uint32_t a_shooter, const void* a_base)
	{
		return a_shooter ? Flyer{ .projectile = a_base, .shooter = a_shooter, .base = a_base } : Flyer{};
	}
}
