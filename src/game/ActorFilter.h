#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

// "Could this actor be one of ours?" answered with no lock (Puppets' engine hooks, which every actor's movement and every
// character controller's step go through while any puppet exists, most of them ordinary NPCs). A bit set of the members'
// addresses, hashed: a member's bit is always set, so a clear bit means "not one of ours" for sure, and only a set bit
// (a member, or now and then another actor sharing its bit) sends the caller on to its locked lookup, which has the last
// word. Rebuilt whole by the one who changes the members, under that owner's lock; each word is stored at once, so a
// reader sees each word old or new: an actor that is a member before and after never reads clear. One just added may read
// clear until the rebuild's store reaches its word (its first engine call then goes to the engine as before), and one
// just removed may read set (the locked lookup finds nothing). Kept free of the game so it can be tested.
class ActorFilter
{
public:
	static constexpr std::size_t WORDS = 64;  // 4096 bits: a handful of members leave nearly every other actor's bit clear
	static constexpr std::size_t BITS = WORDS * 64;

	// The bit of an address: a Fibonacci hash of it, actors being 16-byte aligned and close together.
	[[nodiscard]] static constexpr std::size_t BitOf(std::uintptr_t a_address)
	{
		const std::uint64_t mixed = static_cast<std::uint64_t>(a_address >> 4) * 0x9E3779B97F4A7C15ull;
		return static_cast<std::size_t>(mixed >> 52);  // the top 12 bits: 0 to 4095
	}

	// Whether an actor at a_address may be a member: false only when it is not one.
	[[nodiscard]] bool MayHold(std::uintptr_t a_address) const
	{
		const auto bit = BitOf(a_address);
		return (words_[bit / 64].load(std::memory_order_acquire) >> (bit % 64) & 1u) != 0;
	}

	// The members are now a_members, and only those (the caller holds whatever lock guards them).
	void Rebuild(std::span<const std::uintptr_t> a_members)
	{
		std::array<std::uint64_t, WORDS> next{};
		for (const auto member : a_members) {
			const auto bit = BitOf(member);
			next[bit / 64] |= std::uint64_t{ 1 } << (bit % 64);
		}
		for (std::size_t i = 0; i < WORDS; ++i) {
			words_[i].store(next[i], std::memory_order_release);
		}
	}

private:
	std::array<std::atomic<std::uint64_t>, WORDS> words_{};
};

static_assert(ActorFilter::BitOf(~std::uintptr_t{ 0 }) < ActorFilter::BITS);
