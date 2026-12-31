#pragma once

// A piece F4MPBot built itself, so a game's copy of a friend's piece can be tested with one game (no game or network
// dependency: tests/BuiltPressTests.cpp).
//
//   --own-piece BASEHEX:BENCHHEX:X:Y:Z[:MOVE_SECONDS:MOVE_X:SCRAP_SECONDS]
//
// X:Y:Z is where it stands from the bot's own place (--x --y --z). Reported at the welcome as a game reports what its player
// builds (kReportWorkshopItem), with power (kReportWorkshopPower). Given the last three, it is moved MOVE_X units along x
// after MOVE_SECONDS, and scrapped after SCRAP_SECONDS.

#include "Protocol.h"

#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string_view>

namespace OwnPiece
{
	inline constexpr std::uint32_t REF = 0xFF00B071;  // the piece's reference in the bot's world, which has no other

	struct Piece
	{
		std::uint32_t base = 0;
		std::uint32_t bench = 0;
		float         x = 0, y = 0, z = 0;
		int           moveSeconds = 0;
		float         moveX = 0;
		int           scrapSeconds = 0;  // 0: neither moved nor scrapped

		bool operator==(const Piece&) const = default;

		[[nodiscard]] Protocol::WorkshopItem Placed() const { return { .refId = REF, .base = base, .workshop = bench, .position = { x, y, z } }; }

		[[nodiscard]] Protocol::WorkshopItem Moved() const
		{
			auto item = Placed();
			item.position[0] += moveX;
			return item;
		}

		[[nodiscard]] Protocol::WorkshopItem Scrapped() const
		{
			auto item = Moved();
			item.op = Protocol::WorkshopOp::kScrapped;
			return item;
		}

		[[nodiscard]] Protocol::PowerStates Powered() const { return { 0, { { REF, true } } }; }
	};

	inline std::optional<Piece> Parse(std::string_view a_text)
	{
		std::array<std::string_view, 8> words;
		std::size_t                     count = 0;
		for (;;) {
			const auto colon = a_text.find(':');
			if (count == words.size()) {
				return std::nullopt;
			}
			words[count++] = a_text.substr(0, colon);
			if (colon == std::string_view::npos) {
				break;
			}
			a_text.remove_prefix(colon + 1);
		}
		if (count != 5 && count != 8) {
			return std::nullopt;
		}
		const auto read = [](std::string_view a_word, auto& a_out, auto... a_radix) {
			const auto [end, ec] = std::from_chars(a_word.data(), a_word.data() + a_word.size(), a_out, a_radix...);
			return !a_word.empty() && ec == std::errc{} && end == a_word.data() + a_word.size();
		};
		Piece piece;
		if (!read(words[0], piece.base, 16) || piece.base == 0 || !read(words[1], piece.bench, 16) || piece.bench == 0 || !read(words[2], piece.x) || !read(words[3], piece.y) ||
			!read(words[4], piece.z)) {
			return std::nullopt;
		}
		if (count == 8 && (!read(words[5], piece.moveSeconds) || piece.moveSeconds <= 0 || !read(words[6], piece.moveX) || !read(words[7], piece.scrapSeconds) ||
							  piece.scrapSeconds <= piece.moveSeconds)) {
			return std::nullopt;
		}
		return piece;
	}
}
