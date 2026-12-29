#pragma once

#include "Protocol.h"
#include "game/StorageView.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

// Storage's co-save record ('STOR'): how the save's world stands with a friend's storage (StorageView::Side). Kept free of
// the game so the tests read and write the bytes a save holds; main.cpp hands them to F4SE as they are.
//
// Version 2: the session (8 bytes), the number of our moves still unanswered and each one's container, item and count (4
// bytes each), where our lacking moves start, their number and their indices. Version 3: then the number of our takes whose
// shortfall was given back, and their indices. A record is written in version 2 while nothing in it needs 3: a build from
// before reads only a 2. (Version 1, unreleased builds: the moves alone.)
namespace StorageRecord
{
	inline constexpr std::uint32_t VERSION_2 = 2;
	inline constexpr std::uint32_t VERSION_3 = 3;  // the shortfalls given back

	struct Record
	{
		std::uint64_t                          session = 0;
		std::vector<Protocol::ContainerChange> unanswered;
		std::uint32_t                          lacksFrom = 0;
		std::vector<std::uint32_t>             lacks;
		std::vector<std::uint32_t>             gaveBack;

		// Nothing a load needs to know.
		[[nodiscard]] bool Empty() const { return session == 0 || (unanswered.empty() && lacks.empty() && lacksFrom == 0 && gaveBack.empty()); }
	};

	inline constexpr std::size_t MAX_LENGTH = 12 + 12 * StorageView::MAX_IN_FLIGHT + 8 + 4 * Protocol::MAX_STORAGE_LACKING + 4 + 4 * StorageView::Side::MAX_GAVE_BACK;

	[[nodiscard]] inline Record Of(const StorageView::Side& a_side)
	{
		return { a_side.MovesSession(), a_side.Unanswered(), a_side.LacksFrom(), a_side.Lacking(), a_side.GaveBack() };
	}

	[[nodiscard]] inline std::uint32_t VersionFor(const Record& a_record) { return a_record.gaveBack.empty() ? VERSION_2 : VERSION_3; }

	[[nodiscard]] inline std::vector<std::uint8_t> Encode(const Record& a_record)
	{
		std::vector<std::uint8_t> out;
		const auto                put = [&](const auto& a_value) {
            const auto at = out.size();
            out.resize(at + sizeof(a_value));
            std::memcpy(out.data() + at, &a_value, sizeof(a_value));
		};
		put(a_record.session);
		put(static_cast<std::uint32_t>(a_record.unanswered.size()));
		for (const auto& change : a_record.unanswered) {
			put(change.container);
			put(change.item);
			put(change.count);
		}
		put(a_record.lacksFrom);
		put(static_cast<std::uint32_t>(a_record.lacks.size()));
		for (const auto index : a_record.lacks) {
			put(index);
		}
		if (VersionFor(a_record) >= VERSION_3) {
			put(static_cast<std::uint32_t>(a_record.gaveBack.size()));
			for (const auto index : a_record.gaveBack) {
				put(index);
			}
		}
		return out;
	}

	// Nothing when it doesn't read whole.
	[[nodiscard]] inline std::optional<Record> Decode(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes)
	{
		const auto get = [&](auto& a_value) {
			if (a_bytes.size() < sizeof(a_value)) {
				return false;
			}
			std::memcpy(&a_value, a_bytes.data(), sizeof(a_value));
			a_bytes = a_bytes.subspan(sizeof(a_value));
			return true;
		};
		const auto indices = [&](std::vector<std::uint32_t>& a_out, std::size_t a_most) {
			std::uint32_t count = 0;
			if (!get(count) || count > a_most || a_bytes.size() < count * sizeof(std::uint32_t)) {
				return false;
			}
			a_out.resize(count);
			for (auto& index : a_out) {
				get(index);
			}
			return true;
		};
		Record        record;
		std::uint32_t count = 0;
		if ((a_version != VERSION_2 && a_version != VERSION_3) || !get(record.session) || !get(count) || count > StorageView::MAX_IN_FLIGHT || a_bytes.size() < count * std::size_t{ 12 }) {
			return std::nullopt;
		}
		for (std::uint32_t i = 0; i < count; ++i) {
			Protocol::ContainerChange change{};
			get(change.container);
			get(change.item);
			get(change.count);
			if (Protocol::IsValid(change)) {
				record.unanswered.push_back(change);
			}
		}
		if (!get(record.lacksFrom) || !indices(record.lacks, Protocol::MAX_STORAGE_LACKING) ||
			(a_version >= VERSION_3 && !indices(record.gaveBack, StorageView::Side::MAX_GAVE_BACK)) || !a_bytes.empty()) {
			return std::nullopt;
		}
		return record;
	}
}
