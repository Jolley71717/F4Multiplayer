#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

// The pieces on a power armor frame one game made at runtime and shares as a spawn (FrameShare::SharesMade), shown on the
// copy every other game places of it (0.33.0, Protocol::FrameKit). Up to 0.32 every copy stood empty. The spawn names
// only the frame's base, and a frame's pieces stay each player's own loot (LootScope). So a frame the host's game made
// stood bare in a friend's game until a stand-in climbed into it.
// Now the owner's game reads what its frame holds, as a loan reads its kit (FrameLoans::KitOf, FrameLoan::PickKit), and
// sends it once the server grants the spawn and again whenever it changes (Spawns). Every other game keeps the latest kit
// of each spawn and puts copies of its pieces on its copy of the frame (Equipment::FillFrameCopy), then has the engine
// draw them on it (Equipment::RedrawFramePieces). The core stays off. The copies are only for show, since our player is
// kept out of a friend's frame copy, Transfer included (FriendFrame). A loan of the frame empties the copy and fills it
// with the lent kit, so nothing here changes how a loan goes.
// Kept free of the game so the rules can be tested.
namespace FrameKit
{
	using Clock = std::chrono::steady_clock;
	using Kit = std::vector<Protocol::LentItem>;

	// How often the owner's game reads the pieces of the frames it shares. A piece put on or taken off shows in the other
	// games within this, plus the trip there.
	constexpr auto READ_INTERVAL = std::chrono::milliseconds(500);

	// A condition as the kits are compared by it, in whole percent (-1 stays below every real one). A piece worn down by a
	// fraction of a percent is no news.
	inline long Percent(float a_health)
	{
		return std::isfinite(a_health) ? std::lround(a_health * 100.0f) : -100;
	}

	// Whether two kits show the same suit. That is the same items (base, template combination, mods in any order, core or
	// not, name, condition to the percent), in any order. The slots are only how a kit numbers its items, and mean nothing here.
	inline bool Same(const Kit& a_one, const Kit& a_other)
	{
		if (a_one.size() != a_other.size()) {
			return false;
		}
		using Key = std::tuple<std::uint32_t, std::uint16_t, std::vector<std::tuple<std::uint32_t, std::uint8_t, std::uint8_t>>, bool, std::string, long>;
		const auto keys = [](const Kit& a_kit) {
			std::vector<Key> keys;
			keys.reserve(a_kit.size());
			for (const auto& item : a_kit) {
				std::vector<std::tuple<std::uint32_t, std::uint8_t, std::uint8_t>> mods;
				for (const auto& mod : item.mods) {
					mods.emplace_back(mod.mod, mod.index, mod.rank);
				}
				std::ranges::sort(mods);
				keys.emplace_back(item.base, item.templateIndex, std::move(mods), item.core, item.name, Percent(item.health));
			}
			std::ranges::sort(keys);
			return keys;
		};
		return keys(a_one) == keys(a_other);
	}

	// Whether the owner's game sends the kit it read now (a_sent is the last it sent under this spawn id, if any). The first
	// one always goes, an empty one too, since a copy taken over from a stand-in's parked frame can hold pieces.
	inline bool Due(const std::optional<Kit>& a_sent, const Kit& a_now)
	{
		return !a_sent || !Same(*a_sent, a_now);
	}

	// What goes on a copy, in Equipment::FillFrameCopy's terms. Pieces only, never the core (it is no part of the suit's
	// look, and a core in a copy could be put to use). One entry of mods for each modded piece, found by its base
	// (StandInGear::ModsOf), the first of a base when a kit names it twice. The condition is not carried over. The copy
	// shows the pieces as the engine draws them on any frame.
	struct Pieces
	{
		std::vector<std::uint32_t>       items;
		std::vector<Protocol::ItemMods> mods;

		bool operator==(const Pieces&) const = default;
	};

	inline Pieces PiecesOf(const Kit& a_kit)
	{
		Pieces pieces;
		for (const auto& item : a_kit) {
			if (item.core || item.base == 0) {
				continue;
			}
			pieces.items.push_back(item.base);
			const bool named = std::ranges::any_of(pieces.mods, [&](const Protocol::ItemMods& a_mods) { return a_mods.item == item.base; });
			if (!item.mods.empty() && !named) {
				pieces.mods.push_back({ item.base, item.templateIndex, item.mods });
			}
		}
		return pieces;
	}

	// Whether a copy holding the pieces a_held (their bases, as many of each as it holds) shows what a_pieces would put on
	// it already. A copy Spawns did not fill itself (one taken over from a stand-in's parked frame) is then left as it is,
	// and the engine has nothing to draw again.
	inline bool Holds(std::vector<std::uint32_t> a_held, std::vector<std::uint32_t> a_pieces)
	{
		std::ranges::sort(a_held);
		std::ranges::sort(a_pieces);
		return a_held == a_pieces;
	}

	// Our copy of a friend's frame, as Spawns sees it each frame.
	struct CopyFacts
	{
		bool known = false;     // a kit of that spawn came
		bool there = false;     // our copy is placed, here and not deleted
		bool lent = false;      // lent to our player, and the loan fills it with its own kit (FrameLoans)
		bool occupied = false;  // someone here is in it, or getting in (a stand-in climbing into it among them)
		bool leaving = false;   // someone is being sent out of it (RemotePlayers::BeingSentOut)
		bool done = false;      // the latest kit is on this very copy already
	};

	// Whether the latest kit goes on our copy now. Not while anyone is in it or on the way in or out (what they wear is
	// theirs to bring and take), nor while it is lent to us. Tried again each frame until it can.
	constexpr bool Fills(const CopyFacts& a_facts)
	{
		return a_facts.known && a_facts.there && !a_facts.lent && !a_facts.occupied && !a_facts.leaving && !a_facts.done;
	}
}
