#pragma once

#include "StoryWire.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

// Which built piece of the shared settlement each alias of a shared quest holds in the host's game (Protocol::AliasPiece).
//
// A quest that has the player build something puts the piece into an alias of its own, by its script and in the game of the
// one whose settlement it is. A friend's game shares the stages but has only a copy of the piece, which no script there
// finds: its alias stays empty, and what goes by it (an objective's marker, a talk's condition, a scene) stands still. So the
// host's game tells what its aliases hold, and each friend's game puts its own copy in (src/game/AliasFills.h).
//
// The session file keeps none of it: the host's game tells it afresh after a restart. Kept free of the game so it can be
// tested: tests/AliasPiecesTests.cpp.
namespace AliasPieces
{
	using Alias = std::pair<std::uint32_t, std::uint32_t>;  // (quest, its alias's number)
	using Piece = std::pair<std::uint32_t, std::uint32_t>;  // (who built it, their reference's ID); a ref of 0: none

	inline constexpr std::size_t MAX_TOLD = 256;  // aliases a session holds: a quest mod has a handful that hold a built piece

	inline Alias AliasOf(const Protocol::AliasPiece& a_msg) { return { a_msg.quest, a_msg.alias }; }
	inline Piece PieceOf(const Protocol::AliasPiece& a_msg) { return { a_msg.builder, a_msg.ref }; }

	// What was told last of each alias. The server's (for who joins) and a friend's.
	class Book
	{
	public:
		// Whether it is news. A quest of 0 forgets all.
		bool Take(const Protocol::AliasPiece& a_msg)
		{
			if (a_msg.quest == 0) {
				return Clear();
			}
			const auto alias = AliasOf(a_msg);
			if (a_msg.ref == 0) {
				return _held.erase(alias) > 0;
			}
			const auto it = _held.find(alias);
			if (it == _held.end()) {
				return _held.size() < MAX_TOLD && _held.emplace(alias, PieceOf(a_msg)).second;
			}
			return std::exchange(it->second, PieceOf(a_msg)) != PieceOf(a_msg);
		}

		// The piece is gone for everyone: what is to be told of each alias that held it, forgotten here.
		std::vector<Protocol::AliasPiece> Gone(const Piece& a_piece)
		{
			std::vector<Protocol::AliasPiece> out;
			std::erase_if(_held, [&](const auto& a_entry) {
				if (a_entry.second != a_piece) {
					return false;
				}
				out.push_back({ a_entry.first.first, a_entry.first.second });
				return true;
			});
			return out;
		}

		bool Clear() { return !std::exchange(_held, {}).empty(); }

		[[nodiscard]] std::vector<Protocol::AliasPiece> All() const
		{
			std::vector<Protocol::AliasPiece> out;
			for (const auto& [alias, piece] : _held) {
				out.push_back({ alias.first, alias.second, piece.first, piece.second });
			}
			return out;
		}

		[[nodiscard]] const std::map<Alias, Piece>& Held() const { return _held; }

	private:
		std::map<Alias, Piece> _held;
	};

	// The host's game: what it told, so only a change is told.
	class Reporter
	{
	public:
		// a_looked: every alias that holds a built piece now. What to tell: each new or other one, and each told that holds
		// none any more, empty.
		std::vector<Protocol::AliasPiece> Round(const std::map<Alias, Piece>& a_looked)
		{
			std::vector<Protocol::AliasPiece> out;
			for (const auto& told : _told.All()) {
				if (!a_looked.contains(AliasOf(told))) {
					out.push_back({ told.quest, told.alias });
				}
			}
			for (const auto& msg : out) {
				_told.Take(msg);
			}
			for (const auto& [alias, piece] : a_looked) {
				const Protocol::AliasPiece msg{ alias.first, alias.second, piece.first, piece.second };
				if (piece.second != 0 && _told.Take(msg)) {
					out.push_back(msg);
				}
			}
			return out;
		}

		// All is told again (a welcome, another world). Whether anything was told.
		bool Forget() { return _told.Clear(); }

	private:
		Book _told;
	};
}
