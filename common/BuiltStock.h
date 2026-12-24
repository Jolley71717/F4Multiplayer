#pragma once

#include "Protocol.h"
#include "WorkshopStore.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <vector>

// What the session has put into each container a player built and not taken out since, item by item, as the server numbers
// the changes at it (a built holder: Protocol::ContainerChange::builder). Every game but the builder's shows that in its copy of
// the piece (src/game/BuiltHolders.h, Book: made empty, then each change in session order, a take of more than there is taking
// what there is, the piece's emptying starting it again), so it is the most another player's take at a copy of it can honestly
// be: the rest of the piece is what its builder keeps there of their own, which no copy holds. The builder's own moves count
// like anyone's; their takes are of the piece itself and are never held to it.
//
// What a machine moves (Protocol::MachineMoves) is not numbered: a factory would fill the table every other loot shares, for
// good. Only the sum matters to anyone (a machine runs in its builder's game, which has its own moves already, and a copy shows
// what the piece holds), so it goes into the count here and every game is told the count (Protocol::BuiltContents). Such a
// piece's contents (Summed) are kept in the session's file and sent after a world state; any other's are made again from the
// session's changes when they are read back (Rebuild).
class BuiltStock
{
public:
	using Key = WorkshopStore::Key;  // (builder, their reference ID), as the session keeps the piece

	// Items counted over all pieces, at most, as far as machines go: a put of an item past it is let go (nobody is shown it).
	// What a take does is always counted. A kind costs its map entry here, 8 bytes in the session's file and in a world state.
	static constexpr std::size_t MAX_KINDS = 65536;

	// A numbered change at a built holder (its builder already the key's): booked as a copy books it.
	void Numbered(const Protocol::ContainerChange& a_change)
	{
		if (!Protocol::IsBuiltHolder(a_change)) {
			return;
		}
		const Key key{ a_change.builder, a_change.container };
		if (a_change.item == Protocol::CONTAINER_EMPTIED) {
			Empty(key);
			return;
		}
		Set(key, a_change.item, Of(key, a_change.item) + a_change.count);
	}

	// A change at a built holder that is not numbered. How many of the item the piece has after it, for every game to be told;
	// none when it changed nothing.
	std::optional<std::int32_t> Sum(const Protocol::ContainerChange& a_change)
	{
		if (!Protocol::IsBuiltHolder(a_change) || a_change.item == Protocol::CONTAINER_EMPTIED) {
			return std::nullopt;
		}
		const Key  key{ a_change.builder, a_change.container };
		const auto had = Of(key, a_change.item);
		const auto has = std::clamp<std::int64_t>(had + a_change.count, 0, Protocol::MAX_ITEM_COUNT);
		if (has == had || (had == 0 && kinds >= MAX_KINDS)) {
			return std::nullopt;
		}
		Set(key, a_change.item, has);
		summed.insert(key);
		return static_cast<std::int32_t>(has);
	}

	// What the session has in the piece of a_item.
	[[nodiscard]] std::int64_t Of(const Key& a_key, std::uint32_t a_item) const
	{
		const auto it = stock.find(a_key);
		if (it == stock.end()) {
			return 0;
		}
		const auto item = it->second.find(a_item);
		return item != it->second.end() ? item->second : 0;
	}

	// Whether a take (a_change: count below 0, its builder the key's) by someone other than the piece's builder fits in what
	// the session has in the piece. Anything else fits.
	[[nodiscard]] bool TakeFits(const Protocol::ContainerChange& a_change) const
	{
		if (!Protocol::IsBuiltHolder(a_change) || a_change.count >= 0 || a_change.item == Protocol::CONTAINER_EMPTIED) {
			return true;
		}
		return -static_cast<std::int64_t>(a_change.count) <= Of({ a_change.builder, a_change.container }, a_change.item);
	}

	// Made again from the session's numbered changes, in order (Restore after it, for the pieces machines moved things in).
	void Rebuild(const std::vector<Protocol::IndexedContainerChange>& a_changes)
	{
		Clear();
		for (const auto& change : a_changes) {
			Numbered(change.change);
		}
	}

	// The pieces whose contents the numbered changes don't add up to: a change at them was summed since their last emptying.
	[[nodiscard]] const std::set<Key>& Summed() const { return summed; }

	// All a piece holds, as many packets as it takes (one at least): the first whole. a_builder: as the receiver knows it.
	// a_heard: the receiver's container changes read so far (Protocol::BuiltContents::heard).
	[[nodiscard]] std::vector<Protocol::BuiltContents> Packets(const Key& a_key, std::uint32_t a_builder, std::uint32_t a_asOf, std::uint32_t a_heard = 0) const
	{
		std::vector<Protocol::BuiltContents> out{ { a_builder, a_key.second, a_asOf, true, a_heard, {} } };
		if (const auto it = stock.find(a_key); it != stock.end()) {
			for (const auto& [item, count] : it->second) {
				if (out.back().items.size() == Protocol::MAX_BUILT_CONTENTS) {
					out.push_back({ a_builder, a_key.second, a_asOf, false, a_heard, {} });
				}
				out.back().items.push_back({ item, static_cast<std::int32_t>((std::min<std::int64_t>)(count, Protocol::MAX_ITEM_COUNT)) });
			}
		}
		return out;
	}

	// One of those, read back from the session's file.
	void Restore(const Protocol::BuiltContents& a_contents)
	{
		const Key key{ a_contents.builder, a_contents.refId };
		if (a_contents.whole) {
			Empty(key);
		}
		summed.insert(key);
		for (const auto& stack : a_contents.items) {
			Set(key, stack.item, stack.count);
		}
	}

	void Clear()
	{
		stock.clear();
		summed.clear();
		kinds = 0;
	}

	[[nodiscard]] std::size_t Pieces() const { return stock.size(); }

private:
	using Items = std::map<std::uint32_t, std::int64_t>;

	void Empty(const Key& a_key)
	{
		if (const auto it = stock.find(a_key); it != stock.end()) {
			kinds -= it->second.size();
			stock.erase(it);
		}
		summed.erase(a_key);
	}

	void Set(const Key& a_key, std::uint32_t a_item, std::int64_t a_count)
	{
		auto it = stock.find(a_key);
		if (a_count <= 0) {
			if (it != stock.end()) {
				kinds -= it->second.erase(a_item);
				if (it->second.empty()) {
					stock.erase(it);
				}
			}
			return;
		}
		if (it == stock.end()) {
			it = stock.emplace(a_key, Items{}).first;
		}
		const auto [item, made] = it->second.insert_or_assign(a_item, a_count);
		kinds += made ? 1 : 0;
	}

	std::map<Key, Items> stock;
	std::set<Key>        summed;
	std::size_t          kinds = 0;  // items counted, over all pieces
};
