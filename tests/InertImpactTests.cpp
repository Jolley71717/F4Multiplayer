#include "Test.h"

#include "game/InertImpact.h"
#include "game/InertShot.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

// A friend's stand-in's plain bullet or beam passes through bodies (game/InertImpact.h): which impacts are refused, the
// seven call sites checked before any is patched, the copies' list read with no lock, and a friend's spike or stream.
namespace
{
	// The five bytes of a near call at a_at to a_target.
	std::array<std::uint8_t, 5> CallTo(std::uintptr_t a_at, std::uintptr_t a_target)
	{
		const auto rel = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::intptr_t>(a_target) - static_cast<std::intptr_t>(a_at + 5)));
		return { 0xE8, static_cast<std::uint8_t>(rel), static_cast<std::uint8_t>(rel >> 8), static_cast<std::uint8_t>(rel >> 16), static_cast<std::uint8_t>(rel >> 24) };
	}

	constexpr std::uintptr_t BASE = 0x7FF700000000;
	constexpr std::uintptr_t TARGET = BASE + 0xE4DE70;  // Projectile::IsValidImpact
	// The seven functions as 1.11.240 has them: the cast-hit loop, HandleHits, and the AddImpact of a beam, a missile, a flame,
	// a cone and a grenade.
	constexpr std::array<std::uintptr_t, 7> FUNCTIONS{ BASE + 0xE48C50, BASE + 0xE4E5D0, BASE + 0xE1FB50, BASE + 0xE3CBB0, BASE + 0xE30DE0, BASE + 0xE21E80,
		BASE + 0xE32A00 };

	std::array<std::uintptr_t, 7> Sites()
	{
		std::array<std::uintptr_t, 7> at{};
		for (std::size_t i = 0; i < at.size(); ++i) {
			at[i] = FUNCTIONS[i] + InertImpact::SITES[i].offset;
		}
		return at;
	}

	std::array<std::array<std::uint8_t, 5>, 7> GameBytes()
	{
		const auto                                  at = Sites();
		std::array<std::array<std::uint8_t, 5>, 7> bytes{};
		for (std::size_t i = 0; i < at.size(); ++i) {
			bytes[i] = CallTo(at[i], TARGET);
		}
		return bytes;
	}
}

TEST("inert impact: only a trail's impact on an actor is refused, and only one the engine found valid")
{
	using InertImpact::Refused;
	CHECK(Refused(true, true, true));
	// A trail's impact on a wall, a crate or a door: its look (no force, no damage) stays.
	CHECK(!Refused(true, true, false));
	// Anyone else's shot on an actor (ours, an NPC's, a copy's real one, a stand-in's missile that goes off): the engine's.
	CHECK(!Refused(true, false, true));
	CHECK(!Refused(true, false, false));
	// What the engine refused already (its shooter's own body, a trigger) stays refused, and is not counted as ours.
	CHECK(!Refused(false, true, true));
	CHECK(!Refused(false, false, true));
}

TEST("inert impact: the seven calls of IsValidImpact are where 1.11.240 has them")
{
	// The call sites read from the game: the cast-hit loop +E49908, HandleHits +E4ED3C, BeamProjectile::AddImpact +E1FB6E
	// and MissileProjectile::AddImpact +E3CCC5, then the flame's +E30E4C, the cone's +E21E9E and the grenade's +E32A28.
	const auto at = Sites();
	CHECK(at[0] == BASE + 0xE49908);
	CHECK(at[1] == BASE + 0xE4ED3C);
	CHECK(at[2] == BASE + 0xE1FB6E);
	CHECK(at[3] == BASE + 0xE3CCC5);
	CHECK(at[4] == BASE + 0xE30E4C);
	CHECK(at[5] == BASE + 0xE21E9E);
	CHECK(at[6] == BASE + 0xE32A28);
	static_assert(InertImpact::IS_VALID_IMPACT == 2237061);
	std::array<std::uint64_t, 7> ids{};
	for (std::size_t i = 0; i < ids.size(); ++i) {
		ids[i] = InertImpact::SITES[i].id;
	}
	std::ranges::sort(ids);
	CHECK(std::ranges::adjacent_find(ids) == ids.end());
	CHECK(ids == (std::array<std::uint64_t, 7>{ 2236559, 2236607, 2236731, 2236775, 2236887, 2237022, 2237063 }));
}

TEST("inert impact: all seven sites call IsValidImpact, or none is patched")
{
	const auto at = Sites();
	auto       bytes = GameBytes();
	CHECK(InertImpact::Check(bytes, at, TARGET).All());
	CHECK(InertImpact::Check(bytes, at, TARGET).calling == 7);

	// Another plugin's patch at one site (a call elsewhere): not all.
	bytes[2] = CallTo(at[2], BASE + 0x1000);
	CHECK(!InertImpact::Check(bytes, at, TARGET).All());
	CHECK(InertImpact::Check(bytes, at, TARGET).calling == 6);

	// A jump written over a call (a detour's branch): not a call.
	bytes = GameBytes();
	bytes[0] = { 0xE9, bytes[0][1], bytes[0][2], bytes[0][3], bytes[0][4] };
	CHECK(!InertImpact::Check(bytes, at, TARGET).All());

	// Sites and bytes that don't pair up: nothing is patched.
	bytes = GameBytes();
	CHECK(!InertImpact::Check(std::span(bytes).first(3), at, TARGET).All());
	CHECK(!InertImpact::Check(std::span<const std::array<std::uint8_t, 5>>{}, std::span<const std::uintptr_t>{}, TARGET).All());
}

TEST("inert impact: the trails' copies are listed once each, up to the room there is")
{
	InertImpact::Trails<3> trails;
	int                    a = 0, b = 0, c = 0, d = 0;
	CHECK(!trails.Contains(&a));
	CHECK(!trails.Contains(nullptr));
	CHECK(!trails.Add(nullptr));
	CHECK(trails.Add(&a));
	CHECK(!trails.Add(&a));  // once
	CHECK(trails.Add(&b));
	CHECK(trails.Add(&c));
	CHECK(trails.Size() == 3);
	CHECK(!trails.Add(&d));  // full: d's shots hit as before, nothing else is lost
	CHECK(trails.Contains(&a) && trails.Contains(&b) && trails.Contains(&c));
	CHECK(!trails.Contains(&d));
	CHECK(!trails.Contains(nullptr));
}

TEST("inert impact: a copy listed on one thread is seen whole by readers on others")
{
	// One writer (under the copies' lock in the plugin), readers on the engine's threads: a reader sees either the list
	// before a copy was added or the list with it, never a count that covers a slot not yet written.
	constexpr std::size_t       N = 64;
	InertImpact::Trails<N>      trails;
	std::array<int, N>          copies{};
	std::atomic<bool>           done{ false };
	std::atomic<std::size_t>    misses{ 0 };
	std::vector<std::thread>    readers;
	for (int r = 0; r < 3; ++r) {
		readers.emplace_back([&] {
			while (!done.load()) {
				const auto n = trails.Size();
				for (std::size_t i = 0; i < n; ++i) {
					if (!trails.Contains(&copies[i])) {
						++misses;
					}
				}
			}
		});
	}
	for (auto& copy : copies) {
		CHECK(trails.Add(&copy));
	}
	done = true;
	for (auto& reader : readers) {
		reader.join();
	}
	CHECK(misses.load() == 0);
	CHECK(trails.Size() == N);
}

TEST("inert impact: a stand-in's plain shot that flew from no trail's copy is listed, nothing else")
{
	using InertImpact::Lists;
	// A stand-in's plain bullet or beam launched neutral (no copy to be had), or made from the copy of a record that goes
	// off: the projectile itself is listed, so it passes through bodies as its trail would.
	CHECK(Lists(true, true, false));
	// ... made from an inert copy of a plain record: refused by its base already, not listed again.
	CHECK(!Lists(true, true, true));
	// A stand-in's missile or shell (a record that goes off), or its stream or hitscan round: never listed.
	CHECK(!Lists(true, false, false));
	CHECK(!Lists(true, false, true));
	// A copy's plain shot of the same record (its owner's game reports what it hits), and anyone else's: still hits.
	CHECK(!Lists(false, true, false));
	CHECK(!Lists(false, false, false));
	CHECK(!Lists(false, true, true));
}

namespace
{
	using Ms = std::chrono::milliseconds;
	using InertImpact::Flyer;
	constexpr Ms LIFE{ 12000 };

	// Two records and two shooters' handles (native: an index and an age) to make projectiles of.
	int                      bulletRecord = 1;  // not const: two equal constants may share an address
	int                      beamRecord = 2;
	constexpr std::uint32_t  STAND_IN = 0x00200C41;
	constexpr std::uint32_t  PLAYER = 0x00100014;
}

TEST("inert impact: a listed projectile is refused by its address, form id, shooter and base, until it is forgotten")
{
	InertImpact::Flying<4> flying{ LIFE };
	int                    a = 0, b = 0;
	const Ms               t0{ 1000 };
	const Flyer            shot{ .projectile = &a, .id = 0xFF000801, .shooter = STAND_IN, .base = &bulletRecord };
	CHECK(!flying.Contains(shot, t0));
	CHECK(!flying.Add({ .projectile = nullptr, .id = 1 }, t0).listing);
	CHECK(flying.Size(t0) == 0);

	const auto added = flying.Add(shot, t0);
	CHECK(added.listing);
	CHECK(!added.evicted);  // room: nothing overwritten
	CHECK(flying.Contains(shot, t0));
	CHECK(flying.Contains(shot, t0 + Ms(500)));
	CHECK(flying.Size(t0) == 1);
	// Any part of it another's: not it.
	CHECK(!flying.Contains({ .projectile = &a, .id = 0xFF000802, .shooter = STAND_IN, .base = &bulletRecord }, t0));
	CHECK(!flying.Contains({ .projectile = &b, .id = 0xFF000801, .shooter = STAND_IN, .base = &bulletRecord }, t0));
	CHECK(!flying.Contains({ .projectile = &a, .id = 0xFF000801, .shooter = PLAYER, .base = &bulletRecord }, t0));
	CHECK(!flying.Contains({ .projectile = &a, .id = 0xFF000801, .shooter = STAND_IN, .base = &beamRecord }, t0));
	CHECK(!flying.Contains({ .projectile = nullptr, .id = 0xFF000801, .shooter = STAND_IN, .base = &bulletRecord }, t0));

	// Gone (the engine deleted it, or we ended it): no longer refused, and its slot is free.
	CHECK(!flying.Forget({}));
	CHECK(flying.Forget(added.listing));
	CHECK(!flying.Contains(shot, t0));
	CHECK(!flying.Forget(added.listing));
	CHECK(flying.Size(t0) == 0);
}

TEST("inert impact: the next shot the engine makes at a gone one's address and form id keeps its listing when the gone one is forgotten")
{
	// The engine frees a projectile once it hits and gives its address and form id straight to the next it makes, the same
	// stand-in's next shot as often as not (the plugin logs: FF00116B on one stand-in's shots 2 s apart); the launch
	// hook lists the next before the frame sees the gone one gone.
	InertImpact::Flying<4> flying{ LIFE };
	int                    a = 0;
	const Ms               t0{ 1000 };
	const Flyer            reused{ .projectile = &a, .id = 0xFF00116B, .shooter = STAND_IN, .base = &bulletRecord };
	const auto             first = flying.Add(reused, t0);
	const auto             next = flying.Add(reused, t0 + Ms(2000));  // the first is gone, not yet seen gone
	CHECK(first.listing && next.listing);
	CHECK(!next.evicted);
	CHECK(next.listing.slot == first.listing.slot);  // one entry: the address is the next one's now
	CHECK(next.listing.serial != first.listing.serial);
	CHECK(flying.Size(t0 + Ms(2000)) == 1);
	// The frame sees the first gone: its Forget finds its slot listed anew and leaves the next listed, all its flight.
	CHECK(!flying.Forget(first.listing));
	CHECK(flying.Contains(reused, t0 + Ms(2000)));
	CHECK(flying.Contains(reused, t0 + Ms(2000) + LIFE));
	// Until the next is gone in turn.
	CHECK(flying.Forget(next.listing));
	CHECK(!flying.Contains(reused, t0 + Ms(2000)));

	// Between a listed shot's end and the frame that sees it, our player's shot or an NPC's at its address and form id is
	// not taken for it (another shooter); nor is the same stand-in's shot of another record.
	const auto again = flying.Add(reused, t0 + Ms(3000));
	CHECK(again.listing);
	CHECK(!flying.Contains({ .projectile = &a, .id = 0xFF00116B, .shooter = PLAYER, .base = &bulletRecord }, t0 + Ms(3000)));
	CHECK(!flying.Contains({ .projectile = &a, .id = 0xFF00116B, .shooter = STAND_IN, .base = &beamRecord }, t0 + Ms(3000)));
	// A forget of a listing taken off already (or of another slot's) touches nothing.
	CHECK(!flying.Forget(first.listing));
	CHECK(!flying.Forget(next.listing));
	CHECK(flying.Contains(reused, t0 + Ms(3000)));
}

TEST("inert impact: a listed projectile no one forgot is refused no longer once its life is over")
{
	InertImpact::Flying<2> flying{ LIFE };
	int                    a = 0, b = 0, c = 0;
	const Ms               t0{ 5000 };
	const Flyer            fa{ .projectile = &a, .id = 1, .shooter = STAND_IN, .base = &bulletRecord };
	const Flyer            fb{ .projectile = &b, .id = 2, .shooter = STAND_IN, .base = &bulletRecord };
	const Flyer            fc{ .projectile = &c, .id = 3, .shooter = STAND_IN, .base = &bulletRecord };
	CHECK(!flying.Add(fa, t0).evicted);
	CHECK(flying.Contains(fa, t0 + LIFE));            // the last moment of its life
	CHECK(!flying.Contains(fa, t0 + LIFE + Ms(1)));   // past it: a missed forget no longer counts
	CHECK(flying.Size(t0 + LIFE + Ms(1)) == 0);
	// Its slot is free again: two more fit with nothing still in its life overwritten.
	CHECK(!flying.Add(fb, t0 + LIFE + Ms(1)).evicted);
	CHECK(!flying.Add(fc, t0 + LIFE + Ms(1)).evicted);
	CHECK(flying.Contains(fb, t0 + LIFE + Ms(1)) && flying.Contains(fc, t0 + LIFE + Ms(1)));
	CHECK(!flying.Contains(fa, t0 + LIFE + Ms(1)));
}

TEST("inert impact: the list never grows: with every slot in its life, the oldest is overwritten")
{
	constexpr std::size_t        N = 4;
	InertImpact::Flying<N>       flying{ LIFE };
	std::array<int, N + 3>       shots{};
	std::array<InertImpact::Listing, N + 3> listings{};
	const auto                   flyer = [&](std::size_t i) {
		return Flyer{ .projectile = &shots[i], .id = static_cast<std::uint32_t>(i), .shooter = STAND_IN, .base = &bulletRecord };
	};
	for (std::size_t i = 0; i < N; ++i) {
		const auto added = flying.Add(flyer(i), Ms(100 * i));
		CHECK(!added.evicted);
		listings[i] = added.listing;
	}
	CHECK(flying.Size(Ms(1000)) == N);
	// Full: each new one takes the oldest's slot, and says so (neutralListFull=).
	for (std::size_t i = N; i < shots.size(); ++i) {
		const auto added = flying.Add(flyer(i), Ms(100 * i));
		CHECK(added.evicted);
		listings[i] = added.listing;
		CHECK(flying.Size(Ms(1000)) == N);
	}
	for (std::size_t i = 0; i < shots.size(); ++i) {
		CHECK(flying.Contains(flyer(i), Ms(1000)) == (i >= shots.size() - N));
	}
	// The overwritten ones gone: their forgets leave the slots' newer listings be.
	for (std::size_t i = 0; i < shots.size() - N; ++i) {
		CHECK(!flying.Forget(listings[i]));
	}
	CHECK(flying.Size(Ms(1000)) == N);
	// A load: nothing is left, and no listing from before it takes anything off.
	flying.Clear();
	CHECK(flying.Size(Ms(1000)) == 0);
	for (std::size_t i = 0; i < shots.size(); ++i) {
		CHECK(!flying.Contains(flyer(i), Ms(1000)));
		CHECK(!flying.Forget(listings[i]));
	}
}

TEST("inert impact: a listed projectile is read whole by readers on other threads, never one's address with another's id")
{
	// Launches list and forget on several threads; the impact check reads on the engine's. Projectile i is always listed
	// with id i, shooter i and base i, so a reader that finds &shots[i] with any of j's has read half of one write and half
	// of another.
	constexpr std::size_t    N = 4;
	InertImpact::Flying<N>   flying{ LIFE };
	std::array<int, 8>       shots{};
	std::array<int, 8>       bases{};
	const auto               flyer = [&](std::size_t i, std::size_t j) {
		return Flyer{ .projectile = &shots[i], .id = static_cast<std::uint32_t>(j), .shooter = static_cast<std::uint32_t>(0x100 + j), .base = &bases[j] };
	};
	std::atomic<bool>        done{ false };
	std::atomic<std::size_t> torn{ 0 };
	std::atomic<std::size_t> seen{ 0 };
	std::vector<std::thread> threads;
	for (int r = 0; r < 3; ++r) {
		threads.emplace_back([&] {
			while (!done.load()) {
				for (std::size_t i = 0; i < shots.size(); ++i) {
					for (std::size_t j = 0; j < shots.size(); ++j) {
						if (flying.Contains(flyer(i, j), Ms(0))) {
							(i == j ? seen : torn).fetch_add(1);
						}
					}
				}
			}
		});
	}
	std::vector<std::thread> writers;
	for (int w = 0; w < 2; ++w) {
		writers.emplace_back([&, w] {
			for (int k = 0; k < 20000; ++k) {
				const auto i = static_cast<std::size_t>((k * 3 + w) % shots.size());
				const auto added = flying.Add(flyer(i, i), Ms(0));
				if (k % 3 == 0) {
					flying.Forget(added.listing);
				}
			}
		});
	}
	for (auto& writer : writers) {
		writer.join();
	}
	done = true;
	for (auto& thread : threads) {
		thread.join();
	}
	CHECK(torn.load() == 0);
	CHECK(flying.Size(Ms(0)) <= N);
}

TEST("inert impact: a friend's spike, harpoon, syringe, stream or cone passes through our player with friendly fire off, and still hits an NPC")
{
	using Ms = InertImpact::Flying<InertImpact::MAX_GUNS>::Ms;
	int base = 0;
	int otherBase = 0;
	// An arrow, a flame, a cone, a barrier and a lobbed round that goes off nowhere: whatever the engine still launches itself.
	for (const std::uint32_t motion : { 0x400000u, 0x80000u, 0x100000u, 0x200000u, 0x20000u }) {
		const bool swapped = InertShot::Swaps(true, true, motion, false);
		CHECK(!swapped);
		CHECK(InertImpact::ListsGun(true, swapped));
	}
	// Two friends' stand-ins (handles 0x100001 and 0x100002) in our game. The first fires.
	InertImpact::Flying<InertImpact::MAX_GUNS> guns{ InertImpact::GUN_LIFE };
	guns.Add(InertImpact::GunOf(0x100001, &base), Ms(0));
	const auto refused = [&](std::uint32_t a_shooter, const void* a_base, bool a_ourPlayer, bool a_friendlyFire) {
		return InertImpact::Refused(true, InertImpact::GunPasses(guns.Contains(InertImpact::GunOf(a_shooter, a_base), Ms(2000)), a_ourPlayer, a_friendlyFire), true);
	};
	CHECK(refused(0x100001, &base, true, false));
	CHECK(!refused(0x100001, &base, true, true));    // friendly fire on: it hits our player, whose burn no other game reports
	CHECK(!refused(0x100001, &base, false, false));  // an NPC, or the other friend's stand-in: StandInEffects says what lands
	// The same record fired by the other friend, who hasn't yet, or by an NPC, and another record of the first friend's.
	CHECK(!refused(0x100002, &base, true, false));
	CHECK(!refused(0x900001, &base, true, false));
	CHECK(!refused(0x100001, &otherBase, true, false));
	guns.Add(InertImpact::GunOf(0x100002, &base), Ms(1000));
	CHECK(refused(0x100002, &base, true, false));

	// A copy's shot (an NPC a friend's game runs) and an inert one are not listed, nor is a shooter with no handle.
	CHECK(!InertImpact::ListsGun(false, false));
	CHECK(!InertImpact::ListsGun(true, true));
	guns.Clear();
	guns.Add(InertImpact::GunOf(0, &base), Ms(0));
	CHECK(guns.Size(Ms(0)) == 0);
	CHECK(!guns.Contains(InertImpact::GunOf(0, &base), Ms(0)));
	// A gun held on the trigger is one entry, fresh from its last shot.
	for (int shot = 0; shot < 500; ++shot) {
		CHECK(!guns.Add(InertImpact::GunOf(7, &base), Ms(shot * 200)).evicted);
	}
	CHECK(guns.Size(Ms(99800)) == 1);
	CHECK(guns.Contains(InertImpact::GunOf(7, &base), Ms(99800 + 30000)));
}
