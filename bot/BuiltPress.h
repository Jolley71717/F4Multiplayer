#pragma once

// F4MPBot's presses on pieces another player built, read (no game or network dependency: tests/BuiltPressTests.cpp).
//
//   --press-built BASEHEX:WANT:SECONDS[,...]
//
// Once the bot hears of a built piece of that base (kWorkshopItem, or kWorkshopItems as it joins), it presses it that many
// seconds later, as a friend's game does for a press on its copy (src/game/WorkshopSync.cpp): the piece by its builder's
// own reference, and what the press asks for. WANT is open or closed (a switch, a generator, a door; open is a switch's
// off) or press (a bell, a machine). Each entry presses once, the first such piece heard of.

#include "Protocol.h"

#include <charconv>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace BuiltPress
{
	struct Press
	{
		std::uint32_t       base = 0;
		Protocol::BuiltWant want = Protocol::BuiltWant::kPress;
		int                 seconds = 0;

		bool operator==(const Press&) const = default;
	};

	inline std::optional<Protocol::BuiltWant> WantOf(std::string_view a_word)
	{
		if (a_word == "open") {
			return Protocol::BuiltWant::kOpen;
		}
		if (a_word == "closed") {
			return Protocol::BuiltWant::kClosed;
		}
		if (a_word == "press") {
			return Protocol::BuiltWant::kPress;
		}
		return std::nullopt;
	}

	inline std::optional<Press> ParseOne(std::string_view a_text)
	{
		const auto first = a_text.find(':');
		const auto second = first == std::string_view::npos ? first : a_text.find(':', first + 1);
		if (second == std::string_view::npos) {
			return std::nullopt;
		}
		const auto number = [](std::string_view a_digits, auto& a_out, int a_radix) {
			const auto [end, ec] = std::from_chars(a_digits.data(), a_digits.data() + a_digits.size(), a_out, a_radix);
			return !a_digits.empty() && ec == std::errc{} && end == a_digits.data() + a_digits.size();
		};
		Press      press;
		const auto want = WantOf(a_text.substr(first + 1, second - first - 1));
		if (!want || !number(a_text.substr(0, first), press.base, 16) || press.base == 0 || !number(a_text.substr(second + 1), press.seconds, 10) || press.seconds < 0) {
			return std::nullopt;
		}
		press.want = *want;
		return press;
	}

	// The whole flag: one press or more, none when any of them is wrong.
	inline std::optional<std::vector<Press>> Parse(std::string_view a_value)
	{
		std::vector<Press> out;
		while (true) {
			const auto comma = a_value.find(',');
			const auto press = ParseOne(a_value.substr(0, comma));
			if (!press) {
				return std::nullopt;
			}
			out.push_back(*press);
			if (comma == std::string_view::npos) {
				return out;
			}
			a_value.remove_prefix(comma + 1);
		}
	}
}
