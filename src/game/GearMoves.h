#pragma once

#include "Protocol.h"
#include "game/GearStacks.h"
#include "game/GearWire.h"
#include "game/LootSync.h"
#include "game/StorageGate.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

// Our player's moves of weapons and armor at a container of the pile, from what the engine did (StorageGate::Note) to what the loot
// reports (LootSync::Move, by our own numbers). Where it isn't known which one moved nothing is told: the container is looked at
// again instead (in the host's game listed, in a friend's asked for), so no guess of ours ever comes off anybody's share. At worst
// there are two of a gun.
//
// Kept free of the game so it can be tested (tests/StorageGearPlayTests.cpp, tests/StorageGateTests.cpp).
namespace GearMoves
{
	struct Told
	{
		std::vector<LootSync::Move> moves;
		std::size_t                 unknown = 0;    // bases of which nobody can say what moved
		bool                        again = false;  // the container is to be looked at again
	};

	// a_gift: whether a gift of that kind lies there or is being taken from there. Its copy and the pile's own are told apart by count
	// alone, and which of them our player moved is settled with the server (GiftBook): not told here.
	[[nodiscard]] inline Told Of(const StorageGate::Note& a_note, GearWire::Wire& a_wire, const std::function<bool(const GearStacks::Entry&)>& a_gift)
	{
		Told       out;
		const auto outcome = StorageGate::OutcomeOf(StorageGate::Settle(a_note));
		out.unknown = outcome.unknown;
		for (const auto& change : outcome.moves) {
			const auto number = a_gift(change.entry) ? 0 : a_wire.Number(change.entry);
			if (number == 0 || change.count < -Protocol::MAX_ITEM_COUNT || change.count > Protocol::MAX_ITEM_COUNT) {
				++out.unknown;
				continue;
			}
			out.moves.push_back({ a_note.container, number, static_cast<std::int32_t>(change.count) });
		}
		out.again = out.unknown != 0;
		return out;
	}
}
