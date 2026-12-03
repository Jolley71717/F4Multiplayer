#include "Test.h"

#include "game/InertImpact.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

// A friend's stand-in's plain bullet or beam passes through bodies (game/InertImpact.h): which impacts are refused, the
// four call sites checked before any is patched, and the copies' list read with no lock.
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
	// The four functions as 1.11.240 has them: the cast-hit loop, HandleHits, BeamProjectile's and MissileProjectile's AddImpact.
	constexpr std::array<std::uintptr_t, 4> FUNCTIONS{ BASE + 0xE48C50, BASE + 0xE4E5D0, BASE + 0xE1FB50, BASE + 0xE3CBB0 };

	std::array<std::uintptr_t, 4> Sites()
	{
		std::array<std::uintptr_t, 4> at{};
		for (std::size_t i = 0; i < at.size(); ++i) {
			at[i] = FUNCTIONS[i] + InertImpact::SITES[i].offset;
		}
		return at;
	}

	std::array<std::array<std::uint8_t, 5>, 4> GameBytes()
	{
		const auto                                  at = Sites();
		std::array<std::array<std::uint8_t, 5>, 4> bytes{};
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

TEST("inert impact: the four calls of IsValidImpact are where 1.11.240 has them")
{
	// The call sites read from the game: the cast-hit loop +E49908, HandleHits +E4ED3C, BeamProjectile::AddImpact +E1FB6E
	// and MissileProjectile::AddImpact +E3CCC5.
	const auto at = Sites();
	CHECK(at[0] == BASE + 0xE49908);
	CHECK(at[1] == BASE + 0xE4ED3C);
	CHECK(at[2] == BASE + 0xE1FB6E);
	CHECK(at[3] == BASE + 0xE3CCC5);
	static_assert(InertImpact::IS_VALID_IMPACT == 2237061);
	std::array<std::uint64_t, 4> ids{};
	for (std::size_t i = 0; i < ids.size(); ++i) {
		ids[i] = InertImpact::SITES[i].id;
	}
	std::ranges::sort(ids);
	CHECK(std::ranges::adjacent_find(ids) == ids.end());
	CHECK(ids == (std::array<std::uint64_t, 4>{ 2236559, 2236887, 2237022, 2237063 }));
}

TEST("inert impact: all four sites call IsValidImpact, or none is patched")
{
	const auto at = Sites();
	auto       bytes = GameBytes();
	CHECK(InertImpact::Check(bytes, at, TARGET).All());
	CHECK(InertImpact::Check(bytes, at, TARGET).calling == 4);

	// Another plugin's patch at one site (a call elsewhere): not all.
	bytes[2] = CallTo(at[2], BASE + 0x1000);
	CHECK(!InertImpact::Check(bytes, at, TARGET).All());
	CHECK(InertImpact::Check(bytes, at, TARGET).calling == 3);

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
	constexpr Ms LIFE{ 12000 };
}

TEST("inert impact: a listed projectile is refused by its address and form id, until it is forgotten")
{
	InertImpact::Flying<4> flying{ LIFE };
	int                    a = 0, b = 0;
	const Ms               t0{ 1000 };
	CHECK(!flying.Contains(&a, 0xFF000801, t0));
	CHECK(!flying.Add(nullptr, 1, t0));
	CHECK(flying.Size(t0) == 0);

	CHECK(!flying.Add(&a, 0xFF000801, t0));  // room: nothing overwritten
	CHECK(flying.Contains(&a, 0xFF000801, t0));
	CHECK(flying.Contains(&a, 0xFF000801, t0 + Ms(500)));
	CHECK(flying.Size(t0) == 1);
	// Another projectile the engine made at the same address (an NPC's, our player's), or another at another: not it.
	CHECK(!flying.Contains(&a, 0xFF000802, t0));
	CHECK(!flying.Contains(&b, 0xFF000801, t0));
	CHECK(!flying.Contains(nullptr, 0xFF000801, t0));

	// Listed twice (the same launch): one entry, renewed.
	CHECK(!flying.Add(&a, 0xFF000801, t0 + Ms(100)));
	CHECK(flying.Size(t0 + Ms(100)) == 1);

	// Gone (the engine deleted it, or we ended it): no longer refused, and its slot is free.
	CHECK(!flying.Forget(&a, 0xFF000802));  // not what is listed there
	CHECK(flying.Contains(&a, 0xFF000801, t0));
	CHECK(flying.Forget(&a, 0xFF000801));
	CHECK(!flying.Contains(&a, 0xFF000801, t0));
	CHECK(!flying.Forget(&a, 0xFF000801));
	CHECK(flying.Size(t0) == 0);
}

TEST("inert impact: a listed projectile no one forgot is refused no longer once its life is over")
{
	InertImpact::Flying<2> flying{ LIFE };
	int                    a = 0, b = 0, c = 0;
	const Ms               t0{ 5000 };
	CHECK(!flying.Add(&a, 1, t0));
	CHECK(flying.Contains(&a, 1, t0 + LIFE));            // the last moment of its life
	CHECK(!flying.Contains(&a, 1, t0 + LIFE + Ms(1)));   // past it: the engine's own, ended by then (InertShot::Stale)
	CHECK(flying.Size(t0 + LIFE + Ms(1)) == 0);
	// Its slot is free again: two more fit with nothing still in its life overwritten.
	CHECK(!flying.Add(&b, 2, t0 + LIFE + Ms(1)));
	CHECK(!flying.Add(&c, 3, t0 + LIFE + Ms(1)));
	CHECK(flying.Contains(&b, 2, t0 + LIFE + Ms(1)) && flying.Contains(&c, 3, t0 + LIFE + Ms(1)));
	CHECK(!flying.Contains(&a, 1, t0 + LIFE + Ms(1)));
}

TEST("inert impact: the list never grows: with every slot in its life, the oldest is overwritten")
{
	constexpr std::size_t   N = 4;
	InertImpact::Flying<N>  flying{ LIFE };
	std::array<int, N + 3>  shots{};
	for (std::size_t i = 0; i < N; ++i) {
		CHECK(!flying.Add(&shots[i], static_cast<std::uint32_t>(i), Ms(100 * i)));
	}
	CHECK(flying.Size(Ms(1000)) == N);
	// Full: each new one takes the oldest's slot, and says so (neutralListFull=).
	for (std::size_t i = N; i < shots.size(); ++i) {
		CHECK(flying.Add(&shots[i], static_cast<std::uint32_t>(i), Ms(100 * i)));
		CHECK(flying.Size(Ms(1000)) == N);
	}
	for (std::size_t i = 0; i < shots.size(); ++i) {
		CHECK(flying.Contains(&shots[i], static_cast<std::uint32_t>(i), Ms(1000)) == (i >= shots.size() - N));
	}
	// A load: nothing is left.
	flying.Clear();
	CHECK(flying.Size(Ms(1000)) == 0);
	for (std::size_t i = 0; i < shots.size(); ++i) {
		CHECK(!flying.Contains(&shots[i], static_cast<std::uint32_t>(i), Ms(1000)));
	}
}

TEST("inert impact: a listed projectile is read whole by readers on other threads, never one's address with another's id")
{
	// Launches list and forget on several threads; the impact check reads on the engine's. Projectile i is always listed
	// with id i, so a reader that finds &shots[i] with any other id has read half of one write and half of another.
	constexpr std::size_t           N = 4;
	InertImpact::Flying<N>          flying{ LIFE };
	std::array<int, 8>              shots{};
	std::atomic<bool>               done{ false };
	std::atomic<std::size_t>        torn{ 0 };
	std::atomic<std::size_t>        seen{ 0 };
	std::vector<std::thread>        threads;
	for (int r = 0; r < 3; ++r) {
		threads.emplace_back([&] {
			while (!done.load()) {
				for (std::size_t i = 0; i < shots.size(); ++i) {
					for (std::size_t j = 0; j < shots.size(); ++j) {
						if (flying.Contains(&shots[i], static_cast<std::uint32_t>(j), Ms(0))) {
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
				flying.Add(&shots[i], static_cast<std::uint32_t>(i), Ms(0));
				if (k % 3 == 0) {
					flying.Forget(&shots[i], static_cast<std::uint32_t>(i));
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
