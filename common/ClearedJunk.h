#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

// What a friend had scrapped of the settlement's own things (its trees, wrecks and junk) at a settlement their game runs
// (SettlementRunners.h), before the session: gone in their world, and standing in everybody else's, inside what the friend built
// there. The others' games hide those for the session (src/game/ClearedAway.h); nobody else's save loses them.
//
// - The runner's game tells of each piece as it looks its cells over: scrapped there (cleared), or standing after all (an older
//   save loaded). Never the whole list again, so nothing shows itself for a moment as that friend rejoins or loads.
// - The server takes it only from the game that runs the settlement, passes on what is news, and gives a joiner all of it. It
//   is not saved: the runner's game knows it from its own world.
// - Once the settlement's runner is another, all of it there is forgotten: by the server as it changes, by each game as the new list
//   of runners reaches it (the same change, in the same order). The runner leaving changes nothing, as their pieces stand on.
//
// Kept free of the game and the network so it can be tested: tests/ClearedJunkTests.cpp.
namespace ClearedJunk
{
	// A settlement has a few hundred such things; the most any game may name at one, and in all.
	inline constexpr std::size_t MAX_AT = 4096;
	inline constexpr std::size_t MAX_ALL = 32768;

	// What is known: the server's, and each game's.
	class Book
	{
	public:
		// What of it is news, to pass on; none when nothing is, or no room is left for it.
		std::optional<Protocol::ClearedPieces> Take(const Protocol::ClearedPieces& a_msg)
		{
			Protocol::ClearedPieces news{ a_msg.bench, a_msg.cleared, {} };
			if (a_msg.cleared) {
				auto& here = benches[a_msg.bench];
				for (const auto piece : a_msg.pieces) {
					if (here.contains(piece)) {
						continue;
					}
					if (here.size() >= MAX_AT || size >= MAX_ALL) {
						full = true;
						break;
					}
					here.insert(piece);
					++size;
					news.pieces.push_back(piece);
				}
				if (here.empty()) {
					benches.erase(a_msg.bench);
				}
			} else if (const auto it = benches.find(a_msg.bench); it != benches.end()) {
				for (const auto piece : a_msg.pieces) {
					if (it->second.erase(piece) > 0) {
						--size;
						news.pieces.push_back(piece);
					}
				}
				if (it->second.empty()) {
					benches.erase(it);
				}
			}
			if (news.pieces.empty()) {
				return std::nullopt;
			}
			return news;
		}

		// The settlement's runner is another now.
		void ForgetAt(std::uint32_t a_bench)
		{
			if (const auto it = benches.find(a_bench); it != benches.end()) {
				size -= it->second.size();
				benches.erase(it);
			}
		}

		void Clear() { *this = {}; }

		[[nodiscard]] bool Has(std::uint32_t a_bench, std::uint32_t a_piece) const
		{
			const auto it = benches.find(a_bench);
			return it != benches.end() && it->second.contains(a_piece);
		}

		// The workbench a piece is cleared at; 0 for none.
		[[nodiscard]] std::uint32_t BenchOf(std::uint32_t a_piece) const
		{
			for (const auto& [bench, pieces] : benches) {
				if (pieces.contains(a_piece)) {
					return bench;
				}
			}
			return 0;
		}

		// The settlement's, ascending; null for none.
		[[nodiscard]] const std::set<std::uint32_t>* At(std::uint32_t a_bench) const
		{
			const auto it = benches.find(a_bench);
			return it != benches.end() ? &it->second : nullptr;
		}

		// The workbenches with any, ascending.
		[[nodiscard]] std::vector<std::uint32_t> Benches() const
		{
			std::vector<std::uint32_t> out;
			for (const auto& [bench, pieces] : benches) {
				out.push_back(bench);
			}
			return out;
		}

		// All of it, for a joiner.
		[[nodiscard]] std::vector<Protocol::ClearedPieces> Messages() const
		{
			std::vector<Protocol::ClearedPieces> out;
			for (const auto& [bench, pieces] : benches) {
				for (const auto piece : pieces) {
					if (out.empty() || out.back().bench != bench || out.back().pieces.size() >= Protocol::MAX_CLEARED_PIECES) {
						out.push_back({ bench, true, {} });
					}
					out.back().pieces.push_back(piece);
				}
			}
			return out;
		}

		[[nodiscard]] std::size_t Size() const { return size; }
		// Whether anything was ever left out for want of room (for the log).
		[[nodiscard]] bool Full() const { return full; }

	private:
		std::map<std::uint32_t, std::set<std::uint32_t>> benches;  // workbench -> what is cleared there
		std::size_t                                      size = 0;
		bool                                             full = false;
	};

	// The runner's game: what it found in its world and hasn't told, against what the session knows (its own Book).
	class Teller
	{
	public:
		// A piece looked at in our world, at a settlement our game runs.
		void Saw(const Book& a_known, std::uint32_t a_bench, std::uint32_t a_piece, bool a_cleared)
		{
			if (a_known.Has(a_bench, a_piece) == a_cleared) {
				if (const auto it = waiting.find(a_bench); it != waiting.end()) {
					it->second.erase(a_piece);  // seen the other way before it was told
					if (it->second.empty()) {
						waiting.erase(it);
					}
				}
				return;
			}
			waiting[a_bench][a_piece] = a_cleared;
		}

		// The next message to send, taken into our own Book as sent (the server passes it to the others only); none when all is told.
		std::optional<Protocol::ClearedPieces> Next(Book& a_known)
		{
			while (!waiting.empty()) {
				const auto              it = waiting.begin();
				Protocol::ClearedPieces msg{ it->first, it->second.begin()->second, {} };
				for (auto piece = it->second.begin(); piece != it->second.end() && msg.pieces.size() < Protocol::MAX_CLEARED_PIECES;) {
					if (piece->second != msg.cleared) {
						++piece;
						continue;
					}
					msg.pieces.push_back(piece->first);
					piece = it->second.erase(piece);
				}
				if (it->second.empty()) {
					waiting.erase(it);
				}
				if (auto news = a_known.Take(msg)) {
					return news;
				}
			}
			return std::nullopt;
		}

		void                      ForgetAt(std::uint32_t a_bench) { waiting.erase(a_bench); }
		void                      Clear() { waiting.clear(); }
		[[nodiscard]] std::size_t Waiting() const
		{
			std::size_t out = 0;
			for (const auto& [bench, pieces] : waiting) {
				out += pieces.size();
			}
			return out;
		}

	private:
		std::map<std::uint32_t, std::map<std::uint32_t, bool>> waiting;  // workbench -> piece -> cleared
	};
}
