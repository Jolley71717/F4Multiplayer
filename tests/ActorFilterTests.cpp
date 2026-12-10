#include "Test.h"

#include "game/ActorFilter.h"

#include <cstdint>
#include <vector>

// The lock-free "could this actor be one of ours?" that Puppets' engine hooks ask before their locked lookup
// (src/game/ActorFilter.h).

namespace
{
	// Actors as the game lays them out: 16-byte aligned, a few kilobytes apart, in one heap region.
	std::vector<std::uintptr_t> Actors(std::size_t a_count, std::uintptr_t a_from = 0x1F3A0000000ull, std::uintptr_t a_step = 0xE10ull)
	{
		std::vector<std::uintptr_t> out;
		for (std::size_t i = 0; i < a_count; ++i) {
			out.push_back(a_from + i * a_step);
		}
		return out;
	}
}

TEST("actor filter: empty, no actor is one of ours, so every hook leaves with no lock taken")
{
	const ActorFilter filter;
	for (const auto actor : Actors(2000)) {
		CHECK(!filter.MayHold(actor));
	}
}

TEST("actor filter: every member is always found")
{
	ActorFilter filter;
	const auto  members = Actors(48, 0x1F3A0123450ull, 0x2A70ull);
	filter.Rebuild(members);
	for (const auto member : members) {
		CHECK(filter.MayHold(member));
	}
}

TEST("actor filter: with a few puppets, nearly every other actor of a crowd leaves with no lock taken")
{
	ActorFilter filter;
	const auto  puppets = Actors(8, 0x1F3B0000000ull, 0x10F0ull);
	filter.Rebuild(puppets);
	// A crowd of 2000 ordinary actors elsewhere in the heap.
	std::size_t locked = 0;
	const auto  crowd = Actors(2000, 0x1F3C0000000ull, 0xE10ull);
	for (const auto actor : crowd) {
		locked += filter.MayHold(actor) ? 1 : 0;
	}
	// 8 bits of 4096 set: about 4 of 2000 expected to share one; allow 1%.
	CHECK(locked <= 20);
}

TEST("actor filter: a puppet removed is no member after the rebuild, and the ones kept stay members")
{
	ActorFilter filter;
	auto        members = Actors(6, 0x1F3D0000000ull, 0x3300ull);
	filter.Rebuild(members);
	const auto gone = members.back();
	members.pop_back();
	filter.Rebuild(members);
	for (const auto member : members) {
		CHECK(filter.MayHold(member));
	}
	// Its bit is clear unless a kept member shares it.
	bool shared = false;
	for (const auto member : members) {
		shared = shared || ActorFilter::BitOf(member) == ActorFilter::BitOf(gone);
	}
	CHECK(shared || !filter.MayHold(gone));
	filter.Rebuild({});
	for (const auto member : members) {
		CHECK(!filter.MayHold(member));
	}
}

TEST("actor filter: neighbouring actors spread over the bits")
{
	// 16-byte aligned neighbours must not pile onto a few bits (the hash drops the alignment).
	std::vector<bool> seen(ActorFilter::BITS);
	std::size_t       distinct = 0;
	for (const auto actor : Actors(256, 0x1F3E0000000ull, 0x10ull)) {
		const auto bit = ActorFilter::BitOf(actor);
		CHECK(bit < ActorFilter::BITS);
		if (!seen[bit]) {
			seen[bit] = true;
			++distinct;
		}
	}
	CHECK(distinct >= 240);
}
