#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

// A co-save record of its own ('SHAR') beside the session's container changes ('CONT', ResyncRecord.h): which of the changes that wait
// there are our own player's share handed back to them (LootSync::World::OwnShare), by their numbers. Such a one goes out of its
// container and into their inventory. Written only while one waits. A build from before leaves a record it doesn't know out and
// reads the others as ever (SaveTable::Load).
//
// Version 1: how many, then each one's number (4 bytes each).
namespace ShareRecord
{
	inline constexpr std::uint32_t VERSION = 1;
	inline constexpr std::size_t   MAX_WAITING = 4096;  // LootSync::Loot::MAX_PENDING
	inline constexpr std::size_t   MAX_LENGTH = (1 + MAX_WAITING) * sizeof(std::uint32_t);

	// Nothing for none: no record is written.
	[[nodiscard]] inline std::vector<std::uint8_t> Encode(std::span<const std::uint32_t> a_waiting)
	{
		std::vector<std::uint8_t> out;
		if (a_waiting.empty()) {
			return out;
		}
		const auto count = static_cast<std::uint32_t>(a_waiting.size());
		out.resize(sizeof(count) + a_waiting.size_bytes());
		std::memcpy(out.data(), &count, sizeof(count));
		std::memcpy(out.data() + sizeof(count), a_waiting.data(), a_waiting.size_bytes());
		return out;
	}

	// None for one that doesn't read.
	[[nodiscard]] inline std::optional<std::vector<std::uint32_t>> Decode(std::span<const std::uint8_t> a_bytes)
	{
		std::uint32_t count = 0;
		if (a_bytes.size() < sizeof(count)) {
			return std::nullopt;
		}
		std::memcpy(&count, a_bytes.data(), sizeof(count));
		const auto rest = a_bytes.subspan(sizeof(count));
		if (count > MAX_WAITING || rest.size() != count * sizeof(std::uint32_t)) {
			return std::nullopt;
		}
		std::vector<std::uint32_t> out(count);
		if (count != 0) {
			std::memcpy(out.data(), rest.data(), rest.size());
		}
		return out;
	}
}
