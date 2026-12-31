#pragma once

#include "Protocol.h"
#include "game/SavedIds.h"
#include "game/StorageView.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// Storage's co-save record ('STOR'): how the save's world stands with a friend's storage (StorageView::Side). Kept free of
// the game so the tests read and write the bytes a save holds; main.cpp hands them to F4SE as they are.
//
// Version 2: the session (8 bytes), the number of our moves still unanswered and each one's container, item and count (4
// bytes each), where our lacking moves start, their number and their indices. Version 3: then the number of our takes whose
// shortfall was given back, and their indices. A record is written in version 2 while nothing in it needs 3: a build from
// before reads only a 2. Version 4: then the one pile's (PileStash::Kept): our stash on its way into it (their number; container, item
// and count each), and what the pile's changes did in this world (their number; container and item, how many in 8 bytes, how many
// owed). Written only once the pile did anything here: a record without it has no count (PileStash::adopt). (Version 1, unreleased builds: the moves alone.)
namespace StorageRecord
{
	inline constexpr std::uint32_t VERSION_2 = 2;
	inline constexpr std::uint32_t VERSION_3 = 3;  // the shortfalls given back
	inline constexpr std::uint32_t VERSION_4 = 4;  // the one pile's

	struct Record
	{
		std::uint64_t                          session = 0;
		std::vector<Protocol::ContainerChange> unanswered;
		std::uint32_t                          lacksFrom = 0;
		std::vector<std::uint32_t>             lacks;
		std::vector<std::uint32_t>             gaveBack;
		StorageView::PileStash::Kept           pile = {};

		// Nothing a load needs to know.
		[[nodiscard]] bool Empty() const { return session == 0 || (unanswered.empty() && lacks.empty() && lacksFrom == 0 && gaveBack.empty() && pile.Empty()); }
	};

	inline constexpr std::size_t MAX_LENGTH = 12 + 12 * StorageView::MAX_IN_FLIGHT + 8 + 4 * Protocol::MAX_STORAGE_LACKING + 4 + 4 * StorageView::Side::MAX_GAVE_BACK +
	                                          8 + 12 * StorageView::PileStash::MAX_ON_WAY + 20 * StorageView::PileStash::MAX_BALANCES;

	[[nodiscard]] inline Record Of(const StorageView::Side& a_side, const StorageView::PileStash& a_stash = {})
	{
		return { a_side.MovesSession(), a_side.Unanswered(), a_side.LacksFrom(), a_side.Lacking(), a_side.GaveBack(), a_stash.Keep() };
	}

	[[nodiscard]] inline std::uint32_t VersionFor(const Record& a_record) { return !a_record.pile.Empty() ? VERSION_4 : a_record.gaveBack.empty() ? VERSION_2 : VERSION_3; }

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
		if (VersionFor(a_record) >= VERSION_4) {
			const auto stack = [&](const StorageView::PileStash::Stack& a_stack) {
				put(a_stack.container);
				put(a_stack.item);
				put(a_stack.count);
			};
			put(static_cast<std::uint32_t>(a_record.pile.onWay.size()));
			std::ranges::for_each(a_record.pile.onWay, stack);
			put(static_cast<std::uint32_t>(a_record.pile.balances.size()));
			for (const auto& [key, balance] : a_record.pile.balances) {
				put(key.first);
				put(key.second);
				put(balance.in);
				put(balance.owed);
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
		if (a_version < VERSION_2 || a_version > VERSION_4 || !get(record.session) || !get(count) || count > StorageView::MAX_IN_FLIGHT || a_bytes.size() < count * std::size_t{ 12 }) {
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
			(a_version >= VERSION_3 && !indices(record.gaveBack, StorageView::Side::MAX_GAVE_BACK))) {
			return std::nullopt;
		}
		if (a_version >= VERSION_4) {
			record.pile.counted = true;
			using PileStash = StorageView::PileStash;
			const auto counted = [&](std::size_t a_most, std::size_t a_size) {
				return get(count) && count <= a_most && a_bytes.size() >= count * a_size;
			};
			const auto stack = [&](PileStash::Stack& a_stack) {
				get(a_stack.container);
				get(a_stack.item);
				get(a_stack.count);
				return a_stack.container != 0 && a_stack.item != 0 && a_stack.count != 0 && a_stack.count >= -Protocol::MAX_ITEM_COUNT && a_stack.count <= Protocol::MAX_ITEM_COUNT;
			};
			if (!counted(PileStash::MAX_ON_WAY, 12)) {
				return std::nullopt;
			}
			for (auto i = count; i > 0; --i) {
				PileStash::Stack sent;
				if (!stack(sent) || sent.count < 0) {
					return std::nullopt;
				}
				record.pile.onWay.push_back(sent);
			}
			if (!counted(PileStash::MAX_BALANCES, 20)) {
				return std::nullopt;
			}
			for (auto i = count; i > 0; --i) {
				PileStash::Key     key;
				PileStash::Balance balance;
				get(key.first);
				get(key.second);
				get(balance.in);
				get(balance.owed);
				if (key.first == 0 || key.second == 0 || !Protocol::IsPileSum(balance.in) || balance.owed < 0 || balance.owed > Protocol::MAX_ITEM_COUNT ||
					balance == PileStash::Balance{} || !record.pile.balances.emplace(key, balance).second) {
					return std::nullopt;
				}
			}
		}
		if (!a_bytes.empty()) {
			return std::nullopt;
		}
		return record;
	}

	// The record's containers and items as this game's IDs, one with a plugin that is gone left out (nothing here is moved
	// for it, and the server's changes that name it don't reach this game either). How many were left out.
	inline std::size_t ToOurs(Record& a_record, const SavedIds::ToOurs& a_toOurs)
	{
		const auto take = [&](auto& a_stack) { return SavedIds::Take(a_stack.container, a_toOurs) && SavedIds::Take(a_stack.item, a_toOurs); };
		auto       out = SavedIds::TakeEach(a_record.unanswered, take) + SavedIds::TakeEach(a_record.pile.onWay, take);
		decltype(a_record.pile.balances) balances;
		for (const auto& [saved, balance] : a_record.pile.balances) {
			auto key = saved;
			if (!SavedIds::Take(key.first, a_toOurs) || !SavedIds::Take(key.second, a_toOurs) || !balances.emplace(key, balance).second) {
				++out;
			}
		}
		a_record.pile.balances = std::move(balances);
		return out;
	}
}
