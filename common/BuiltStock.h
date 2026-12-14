#pragma once

#include "Protocol.h"
#include "WorkshopStore.h"

#include <cstdint>
#include <map>
#include <vector>

// What the session has put into each container a player built and not taken out since, item by item, as the server numbers
// the changes at it (a built holder: Protocol::ContainerChange::builder). Every game but the builder's shows that in its copy of
// the piece (src/game/BuiltHolders.h, Book: made empty, then each change in session order, a take of more than there is taking
// what there is, the piece's emptying starting it again), so it is the most another player's take at a copy of it can honestly
// be: the rest of the piece is what its builder keeps there of their own, which no copy holds. The builder's own moves count
// like anyone's; their takes are of the piece itself and are never held to it. Not saved: made again from the session's changes
// when they are read back (Rebuild).
class BuiltStock
{
public:
	using Key = WorkshopStore::Key;  // (builder, their reference ID), as the session keeps the piece

	// A numbered change at a built holder (its builder already the key's): booked as a copy books it.
	void Numbered(const Protocol::ContainerChange& a_change)
	{
		if (!Protocol::IsBuiltHolder(a_change)) {
			return;
		}
		const Key key{ a_change.builder, a_change.container };
		if (a_change.item == Protocol::CONTAINER_EMPTIED) {
			stock.erase(key);
			return;
		}
		auto it = stock.find(key);
		if (it == stock.end()) {
			if (a_change.count <= 0) {
				return;
			}
			it = stock.emplace(key, Items{}).first;
		}
		auto& count = it->second[a_change.item];
		count += a_change.count;
		if (count <= 0) {
			it->second.erase(a_change.item);
			if (it->second.empty()) {
				stock.erase(it);
			}
		}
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

	// Made again from the session's numbered changes, in order.
	void Rebuild(const std::vector<Protocol::IndexedContainerChange>& a_changes)
	{
		stock.clear();
		for (const auto& change : a_changes) {
			Numbered(change.change);
		}
	}

	void Clear() { stock.clear(); }

	[[nodiscard]] std::size_t Pieces() const { return stock.size(); }

private:
	using Items = std::map<std::uint32_t, std::int64_t>;
	std::map<Key, Items> stock;
};
