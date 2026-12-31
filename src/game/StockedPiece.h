#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <utility>

// A container a friend places at the host's settlement whose base holds things of its own (a footlocker, a desk). Workshop
// mode empties what it builds, but a script, a mod or the console places one with its base's loot in it. The host's game
// builds the piece empty, and the friend's reference becomes our copy of it (WorkshopSync's Adopt): what it came with would
// count as things our player kept in the copy, and go to their pockets as the copy goes. So what it came with is noted as it
// is asked of the host, and comes out as it becomes a copy. What our player put in meanwhile stays theirs, and a piece that
// stays our own keeps its loot. Free of the game, for the tests.
namespace StockedPiece
{
	using Items = std::map<std::uint32_t, std::int64_t>;  // item base -> how many

	inline constexpr std::size_t MAX_PIECES = 256;  // noted at once; one past them keeps what it holds, as before

	// What of what a piece came with is taken out of it, by what it holds now: what our player took of it already is theirs.
	[[nodiscard]] inline Items ToTakeOut(const Items& a_cameWith, const Items& a_holds)
	{
		Items out;
		for (const auto& [item, count] : a_cameWith) {
			const auto it = a_holds.find(item);
			if (const auto take = it != a_holds.end() ? (std::min)(count, it->second) : 0; take > 0) {
				out.emplace(item, take);
			}
		}
		return out;
	}

	// What each piece that waits for the host came with, by its runtime ID and its handle (the ID may be another piece's later).
	class Book
	{
	public:
		// False: no room, or the piece is noted already (what is in it since may be our player's).
		bool Note(std::uint32_t a_piece, std::uint32_t a_handle, Items a_items)
		{
			if (const auto it = pieces.find(a_piece); it != pieces.end()) {
				if (it->second.first == a_handle) {
					return false;
				}
				pieces.erase(it);  // another piece had the ID
			}
			if (pieces.size() >= MAX_PIECES) {
				return false;
			}
			pieces.emplace(a_piece, std::pair{ a_handle, std::move(a_items) });
			return true;
		}

		// What the piece came with, and forgotten: it is a copy now, or gone. Nothing for another piece under the ID.
		[[nodiscard]] Items Take(std::uint32_t a_piece, std::uint32_t a_handle)
		{
			const auto it = pieces.find(a_piece);
			if (it == pieces.end()) {
				return {};
			}
			auto items = it->second.first == a_handle ? std::move(it->second.second) : Items{};
			pieces.erase(it);
			return items;
		}

		void                      Clear() { pieces.clear(); }
		[[nodiscard]] std::size_t Size() const { return pieces.size(); }

	private:
		std::unordered_map<std::uint32_t, std::pair<std::uint32_t, Items>> pieces;
	};
}
