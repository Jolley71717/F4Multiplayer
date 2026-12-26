#pragma once

// How F4MPBot walks its circle, and what it wears and holds meanwhile (no game or network dependency:
// tests/BotWalkTests.cpp).
//
//   --radius UNITS --speed UNITS   the circle, and units a second. A radius of 0 stands still
//   --wear HEX[,HEX...]            the gear reported at the welcome, base forms
//   --wear-then HEX[,HEX...]       reported CHANGE seconds later in its place, so a change is seen too
//   --draw SECONDS                 its weapon is out for that long, then away for as long, and so on
//   --sneak SECONDS                it crouches for that long, then stands up for as long, and so on

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace WalkArgs
{
	inline constexpr float CHANGE = 30.0f;

	// How far round the circle it gets in a_seconds, in radians. None on a circle without a size.
	[[nodiscard]] inline float Turn(float a_seconds, float a_speed, float a_radius)
	{
		const float turn = a_radius != 0.0f ? a_seconds * a_speed / a_radius : 0.0f;
		return std::isfinite(turn) ? turn : 0.0f;
	}

	// Base forms in hex, split by commas. Nothing when one of them is not a number, or is 0.
	[[nodiscard]] inline std::optional<std::vector<std::uint32_t>> ParseItems(std::string_view a_text)
	{
		std::vector<std::uint32_t> out;
		for (std::size_t at = 0; at <= a_text.size();) {
			const auto    end = (std::min)(a_text.find(',', at), a_text.size());
			std::uint32_t item = 0;
			const auto [last, error] = std::from_chars(a_text.data() + at, a_text.data() + end, item, 16);
			if (error != std::errc{} || last != a_text.data() + end || item == 0) {
				return std::nullopt;
			}
			out.push_back(item);
			at = end + 1;
		}
		return out;
	}

	// Whether its weapon is out, or it is crouched, a_seconds after the start. a_each 0: never.
	[[nodiscard]] inline bool Out(float a_seconds, float a_each)
	{
		return a_each > 0.0f && std::fmod(a_seconds, 2.0f * a_each) < a_each;
	}
}
