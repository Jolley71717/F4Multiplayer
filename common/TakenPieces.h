#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

// Which pieces of the host's settlements have a settler: stores, crops, beds, guard posts (Protocol::TakenPieces).
//
// Workshop mode's card shows a warning on a piece that wants a settler and has none. It reads the piece's owner, which the
// workshop's scripts set in the host's game alone, so a friend saw every one of the host's pieces as unoccupied. The friend's
// copy is given no owner: a save holds the copies, and other parts of the game ask for an owner too. Only the card's own
// question is answered (WorkshopSync::InstallTaken), from what the host's game says here. Nobody is named: the card names nobody.
//
// - The host's game (Reporter): for each settlement of its player's that is loaded, its pieces with a living settler, told
//   when they change. One that isn't loaded keeps what was told.
// - The server (Book): the latest list per workbench, from the host's own game alone and only under the shared workshop's rule;
//   each change to the others, all of them to a joiner, forgotten when the host's game leaves.
// - A friend's game (Book): the list of the settlement workshop mode is open at.
//
// Kept free of the game so it can be tested: tests/TakenPiecesTests.cpp.
namespace TakenPieces
{
	inline constexpr std::size_t MAX_BENCHES = 256;  // as the settlers' lists (SettlerRoster.h)

	// As they go on the wire: no 0, none twice, ascending, at most MAX_TAKEN_PIECES.
	[[nodiscard]] inline std::vector<std::uint32_t> Normal(std::vector<std::uint32_t> a_pieces)
	{
		std::erase(a_pieces, 0u);
		std::ranges::sort(a_pieces);
		a_pieces.erase(std::unique(a_pieces.begin(), a_pieces.end()), a_pieces.end());
		if (a_pieces.size() > Protocol::MAX_TAKEN_PIECES) {
			a_pieces.resize(Protocol::MAX_TAKEN_PIECES);
		}
		return a_pieces;
	}

	class Book
	{
	public:
		// Whether it changed what is kept. Workbench 0 forgets them all.
		bool Take(const Protocol::TakenPieces& a_msg)
		{
			if (a_msg.bench == 0) {
				return Clear();
			}
			auto       pieces = Normal(a_msg.pieces);
			const auto it = lists.find(a_msg.bench);
			if (pieces.empty()) {
				return lists.erase(a_msg.bench) != 0;
			}
			if (it != lists.end() ? it->second == pieces : lists.size() >= MAX_BENCHES) {
				return false;
			}
			lists[a_msg.bench] = std::move(pieces);
			return true;
		}

		// The settlements a_which names are forgotten, as BenchNumbersBook::Book::Drop: the words that say so.
		template <class Which>
		std::vector<Protocol::TakenPieces> Drop(Which&& a_which)
		{
			std::vector<Protocol::TakenPieces> out;
			std::erase_if(lists, [&](const auto& a_entry) {
				const bool goes = a_which(a_entry.first);
				if (goes) {
					out.push_back({ a_entry.first, {} });
				}
				return goes;
			});
			if (!out.empty() && lists.empty()) {
				return { Protocol::TakenPieces{} };
			}
			std::ranges::sort(out, {}, &Protocol::TakenPieces::bench);
			return out;
		}

		// Whether there was anything to forget.
		bool Clear() { return std::exchange(lists, {}).size() != 0; }

		[[nodiscard]] std::vector<Protocol::TakenPieces> All() const
		{
			std::vector<Protocol::TakenPieces> out;
			for (const auto& [bench, pieces] : lists) {
				out.push_back({ bench, pieces });
			}
			return out;
		}

		[[nodiscard]] std::span<const std::uint32_t> Of(std::uint32_t a_bench) const
		{
			const auto it = lists.find(a_bench);
			return it != lists.end() ? std::span<const std::uint32_t>{ it->second } : std::span<const std::uint32_t>{};
		}

		[[nodiscard]] std::size_t Benches() const { return lists.size(); }

	private:
		std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> lists;  // never an empty one
	};

	// The host's game: what it told, so only a change is told.
	class Reporter
	{
	public:
		// a_loaded: every settlement that was looked at now, with its taken pieces (none: an empty list). The lists to send. A
		// settlement with none, never told, is told nothing.
		std::vector<Protocol::TakenPieces> Round(std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> a_loaded)
		{
			std::vector<Protocol::TakenPieces> out;
			for (auto& [bench, pieces] : a_loaded) {
				if (!Protocol::IsShareableRef(bench)) {
					continue;
				}
				Protocol::TakenPieces list{ bench, Normal(std::move(pieces)) };
				if (told.Take(list)) {
					out.push_back(std::move(list));
				}
			}
			std::ranges::sort(out, {}, &Protocol::TakenPieces::bench);
			return out;
		}

		// All is told again (a welcome, or our world was loaded). Whether anything was told.
		bool Forget() { return told.Clear(); }

		// Another player's game runs that settlement now, or ours does again: what was told of it is kept by nobody.
		void ForgetAt(std::uint32_t a_bench) { told.Drop([&](std::uint32_t a_told) { return a_told == a_bench; }); }

		[[nodiscard]] std::size_t Benches() const { return told.Benches(); }

	private:
		Book told;
	};
}
