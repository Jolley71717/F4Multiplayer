#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

// Which of an actor's worn pieces shows in a biped slot that more than one of them wants. Kept free of the game so it can
// be tested.
//
// A piece of armor (ARMO) draws through its addons (ARMA), and each addon names the slots its model fills, which can be
// more than the slots the piece itself takes. The engine takes a worn piece off only when the pieces' own slots overlap
// (+CAEBC0, ID 2230482). So two worn pieces can want the same slot for their models. The higher addon priority wins, and
// on equal priority the addon that was there first stays (+3597E0, ID 2194347). The order the pieces go on in then decides
// what is seen. Layering mods are full of such ties, and the base game has a few (a Brotherhood uniform's gloves and a
// wedding ring). A friend's stand-in dressed in another order than its owner showed another body than theirs.
namespace BipedTies
{
	constexpr std::size_t SLOTS = 32;  // the biped slots armor fills, 30 to 61
	constexpr int         FIRST_SLOT = 30;

	struct Addon
	{
		std::uint32_t id = 0;
		std::uint32_t slots = 0;  // a bit a slot, slot 30 the lowest
		std::uint8_t  priority = 0;  // for the wearer's sex
	};

	// One piece, with the addons the engine draws of it.
	struct Piece
	{
		std::uint32_t      item = 0;
		std::uint32_t      slots = 0;  // the piece's own, which decide what comes off for what
		std::vector<Addon> addons;
	};

	struct Claim
	{
		std::uint32_t item = 0;
		std::uint32_t addon = 0;

		bool operator==(const Claim&) const = default;
	};

	// A slot that two or more pieces want with the same, highest priority: the first of them to go on holds it.
	struct Tie
	{
		int                slot = 0;  // 30 to 61
		std::vector<Claim> claims;    // in the order of the pieces

		bool operator==(const Tie&) const = default;
	};

	inline std::vector<Tie> Find(const std::vector<Piece>& a_pieces)
	{
		std::vector<Tie> out;
		for (std::size_t bit = 0; bit < SLOTS; ++bit) {
			const auto         mask = std::uint32_t{ 1 } << bit;
			int                top = -1;
			std::vector<Claim> claims;
			for (const auto& piece : a_pieces) {
				for (const auto& addon : piece.addons) {
					if ((addon.slots & mask) == 0 || addon.priority < top) {
						continue;
					}
					if (addon.priority > top) {
						top = addon.priority;
						claims.clear();
					}
					// A piece counts once, and so does an addon two pieces share: they show the same.
					if (std::ranges::none_of(claims, [&](const Claim& a_claim) { return a_claim.item == piece.item || a_claim.addon == addon.id; })) {
						claims.push_back({ piece.item, addon.id });
					}
				}
			}
			if (claims.size() > 1) {
				out.push_back({ FIRST_SLOT + static_cast<int>(bit), std::move(claims) });
			}
		}
		return out;
	}

	// Whether a change put on over what a stand-in wears would leave a tied slot to another piece than its owner's order
	// does, so that it is to be dressed afresh instead. The new pieces go on after the ones it has on, and at the end of
	// its inventory, whatever their place in the owner's list.
	// a_wanted: what it is to wear, in the owner's order. a_pieces: those pieces and any it wears that come off.
	// a_worn: what it wears. a_carried: what its inventory holds, in that order. a_replaced: those of a_wanted whose copy
	// is taken away and given again.
	inline bool OrderLost(const std::vector<std::uint32_t>& a_wanted, const std::vector<Piece>& a_pieces, const std::vector<std::uint32_t>& a_worn,
		std::vector<std::uint32_t> a_carried, const std::vector<std::uint32_t>& a_replaced)
	{
		const auto ties = Find(a_pieces);
		if (ties.empty()) {
			return false;
		}
		// Its inventory as the change leaves it: the engine fills the place of an item gone with the last one (+34F170,
		// ID 2194190), and puts a new one at the end (+34F290, ID 2194191).
		for (const auto item : a_wanted) {
			auto at = std::ranges::find(a_carried, item);
			if (at != a_carried.end() && std::ranges::contains(a_replaced, item)) {
				*at = a_carried.back();
				a_carried.pop_back();
				at = a_carried.end();
			}
			if (at == a_carried.end()) {
				a_carried.push_back(item);
			}
		}
		const auto on = [&](std::uint32_t a_item) { return std::ranges::contains(a_worn, a_item) && !std::ranges::contains(a_replaced, a_item); };
		const auto slotsOf = [&](std::uint32_t a_item) {
			const auto it = std::ranges::find(a_pieces, a_item, &Piece::item);
			return it != a_pieces.end() ? it->slots : 0;
		};
		const auto place = [](const std::vector<std::uint32_t>& a_list, std::uint32_t a_item) { return std::ranges::find(a_list, a_item) - a_list.begin(); };
		for (const auto& tie : ties) {
			for (const auto& one : tie.claims) {
				if (!std::ranges::contains(a_wanted, one.item)) {
					continue;
				}
				for (const auto& other : tie.claims) {
					if (one.item == other.item) {
						continue;
					}
					if (!std::ranges::contains(a_wanted, other.item)) {
						// It comes off, but only after the new piece found the slot taken. Where the pieces' own slots overlap,
						// the engine takes it off first.
						if (on(other.item) && !on(one.item) && (slotsOf(one.item) & slotsOf(other.item)) == 0) {
							return true;
						}
						continue;
					}
					if (place(a_wanted, one.item) < place(a_wanted, other.item) &&
						((on(other.item) && !on(one.item)) || place(a_carried, other.item) < place(a_carried, one.item))) {
						return true;
					}
				}
			}
		}
		return false;
	}

	constexpr std::uint32_t BODY = std::uint32_t{ 1 } << (33 - FIRST_SLOT);

	// The pieces a stand-in goes without because this game's records don't let them be worn with the others. Their owner
	// wears them all, so the records differ: a mod that moves the pieces' own slots to let armor go over any outfit runs in one
	// game only, or loses to another plugin here. The engine takes off whatever overlaps the piece put on last (+CAEBC0, ID
	// 2230482), which left a friend in a chest piece and nothing under it. The piece on the body is kept, then the others in
	// the owner's order. Empty wherever both games have the same slots.
	inline std::vector<std::uint32_t> LeftOff(const std::vector<Piece>& a_pieces)
	{
		std::vector<std::uint32_t> out;
		std::uint32_t              taken = 0;
		for (const bool body : { true, false }) {
			for (const auto& piece : a_pieces) {
				if (((piece.slots & BODY) != 0) != body) {
					continue;
				}
				if ((piece.slots & taken) != 0) {
					out.push_back(piece.item);
				} else {
					taken |= piece.slots;
				}
			}
		}
		return out;
	}

	// The addons the engine draws of a piece (+4629D0, ID 2198529), given the index of each addon that fits the wearer's race
	// and the index the piece's copy names: every one of index 0, and those of the index named, or else of the highest one
	// below it. True for each that is drawn.
	inline std::vector<bool> Drawn(const std::vector<std::uint16_t>& a_indexes, std::uint16_t a_named)
	{
		std::uint16_t best = 0;
		for (const auto index : a_indexes) {
			if (index <= a_named && index > best) {
				best = index;
			}
		}
		std::vector<bool> out;
		std::ranges::transform(a_indexes, std::back_inserter(out), [&](std::uint16_t a_index) { return a_index == 0 || a_index == best; });
		return out;
	}
}
