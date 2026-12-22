#pragma once

// F4MPBot's power armor frame flags, read (no game or network dependency: tests/FrameArgsTests.cpp).
//
//   --frame BASEHEX[:SPAWNHEX]          shares a frame made during play, as the game shares one (a kReportSpawn of the
//                                       frame's base at --x --y --z under a spawn id, FFB07001 unless given)
//   --frame-kit ITEM[,ITEM...]          then its pieces (a kReportFrameKit once the spawn is sent)
//   --frame-kit-later SECONDS:ITEM,...  and later a new kit, the frame's pieces after a change (fewer, or others)
//
// An ITEM is a base form in hex, a piece's armor or, as core:HEX, the fusion core. The slots are numbered in order, as
// a loan's kit is (Protocol::LentItem). An empty list (--frame-kit-later 5:) is a frame with nothing on it.

#include "Protocol.h"

#include <charconv>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace FrameArgs
{
	inline constexpr std::uint32_t DEFAULT_SPAWN_ID = 0xFFB07001;

	struct Frame
	{
		std::uint32_t base = 0;
		std::uint32_t spawnId = DEFAULT_SPAWN_ID;

		bool operator==(const Frame&) const = default;
	};

	struct LaterKit
	{
		int                             seconds = 0;
		std::vector<Protocol::LentItem> kit;
	};

	namespace detail
	{
		inline std::optional<std::uint32_t> Hex(std::string_view a_text)
		{
			std::uint32_t value = 0;
			if (a_text.empty() || a_text.size() > 8) {
				return std::nullopt;
			}
			const auto [end, ec] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value, 16);
			if (ec != std::errc{} || end != a_text.data() + a_text.size() || value == 0) {
				return std::nullopt;
			}
			return value;
		}
	}

	// --frame's value. The spawn id must be one a game shares a runtime reference under (Protocol::IsSpawnRef).
	inline std::optional<Frame> ParseFrame(std::string_view a_value)
	{
		const auto colon = a_value.find(':');
		const auto base = detail::Hex(a_value.substr(0, colon));
		if (!base) {
			return std::nullopt;
		}
		Frame frame{ *base, DEFAULT_SPAWN_ID };
		if (colon != std::string_view::npos) {
			const auto id = detail::Hex(a_value.substr(colon + 1));
			if (!id || !Protocol::IsSpawnRef(*id)) {
				return std::nullopt;
			}
			frame.spawnId = *id;
		}
		return frame;
	}

	// A kit's items, comma separated. At most MAX_LENT_ITEMS, one core at most.
	inline std::optional<std::vector<Protocol::LentItem>> ParseKit(std::string_view a_value)
	{
		std::vector<Protocol::LentItem> kit;
		bool                            core = false;
		while (!a_value.empty()) {
			const auto comma = a_value.find(',');
			auto       word = a_value.substr(0, comma);
			a_value = comma == std::string_view::npos ? std::string_view{} : a_value.substr(comma + 1);
			Protocol::LentItem item;
			if (word.starts_with("core:")) {
				if (core) {
					return std::nullopt;
				}
				core = item.core = true;
				word.remove_prefix(5);
			}
			const auto base = detail::Hex(word);
			if (!base || kit.size() == Protocol::MAX_LENT_ITEMS) {
				return std::nullopt;
			}
			item.slot = static_cast<std::uint8_t>(kit.size());
			item.base = *base;
			kit.push_back(std::move(item));
		}
		return kit;
	}

	// --frame-kit-later's value: SECONDS:ITEM,...
	inline std::optional<LaterKit> ParseLaterKit(std::string_view a_value)
	{
		const auto colon = a_value.find(':');
		if (colon == std::string_view::npos || colon == 0) {
			return std::nullopt;
		}
		LaterKit   later;
		const auto secs = a_value.substr(0, colon);
		const auto [end, ec] = std::from_chars(secs.data(), secs.data() + secs.size(), later.seconds);
		if (ec != std::errc{} || end != secs.data() + secs.size() || later.seconds < 0) {
			return std::nullopt;
		}
		auto kit = ParseKit(a_value.substr(colon + 1));
		if (!kit) {
			return std::nullopt;
		}
		later.kit = std::move(*kit);
		return later;
	}
}
