#pragma once

// F4MPBot --replay <file>: a recorded movement played back as the bot's own player states, in place of its walk around a
// circle. One sample a line, '#' starts a comment:
//
//   <ms> <x> <y> <z> [<heading degrees> [<speed> [<moveMode hex> [<flags hex> [<direction 0-255> [<pitch degrees>]]]]]]
//
// ms is the sample's time from the start of the recording. Samples must come in time order. A missing field keeps the
// one before (0 on the first line). The bot sends, at its own 30 Hz, the newest sample whose time has come, so a recording
// made at any rate plays at its own pace. With --replay-loop 1 it starts over after the last sample. The positions are
// the recording's own unless --replay-offset 1, which moves the whole path so its first sample is at --x --y --z (a path
// recorded anywhere played where the game is).
//
// Recording one from a real session is a follow-up (docs/FASTLANE.md): the engine trace's CSV of a player has these
// columns, so a converter is a few lines.
//
// No game or network dependency: tests/ReplayTests.cpp.

#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Replay
{
	struct Sample
	{
		std::uint32_t ms = 0;
		float         x = 0, y = 0, z = 0;
		float         headingDeg = 0;
		float         speed = 0;
		std::uint16_t moveMode = 0;
		std::uint8_t  flags = 0;
		std::uint8_t  direction = 0;
		float         pitchDeg = 0;

		bool operator==(const Sample&) const = default;
	};

	struct Parsed
	{
		std::vector<Sample> samples;
		std::string         error;  // empty when it read; else "line N: why"
	};

	namespace detail
	{
		inline std::vector<std::string_view> Words(std::string_view a_line)
		{
			std::vector<std::string_view> out;
			std::size_t                   i = 0;
			while (i < a_line.size()) {
				while (i < a_line.size() && (a_line[i] == ' ' || a_line[i] == '\t' || a_line[i] == '\r' || a_line[i] == ',')) {
					++i;
				}
				const auto from = i;
				while (i < a_line.size() && a_line[i] != ' ' && a_line[i] != '\t' && a_line[i] != '\r' && a_line[i] != ',') {
					++i;
				}
				if (i > from) {
					out.push_back(a_line.substr(from, i - from));
				}
			}
			return out;
		}

		template <class T>
		bool Number(std::string_view a_text, T& a_out, int a_base = 10)
		{
			if constexpr (std::is_floating_point_v<T>) {
				const auto [end, ec] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), a_out);
				return ec == std::errc{} && end == a_text.data() + a_text.size();
			} else {
				const auto [end, ec] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), a_out, a_base);
				return ec == std::errc{} && end == a_text.data() + a_text.size();
			}
		}
	}

	// A recording's text, read. Empty samples with an error when a line is wrong (a game test should not run on half a path).
	inline Parsed Parse(std::string_view a_text)
	{
		Parsed      out;
		Sample      last;
		std::size_t lineNo = 0;
		while (!a_text.empty()) {
			const auto eol = a_text.find('\n');
			auto       line = a_text.substr(0, eol);
			a_text = eol == std::string_view::npos ? std::string_view{} : a_text.substr(eol + 1);
			++lineNo;
			if (const auto hash = line.find('#'); hash != std::string_view::npos) {
				line = line.substr(0, hash);
			}
			const auto w = detail::Words(line);
			if (w.empty()) {
				continue;
			}
			const auto fail = [&](std::string_view a_why) {
				out.samples.clear();
				out.error = "line " + std::to_string(lineNo) + ": " + std::string(a_why);
				return out;
			};
			if (w.size() < 4 || w.size() > 10) {
				return fail("wants <ms> <x> <y> <z> [heading] [speed] [moveMode] [flags] [direction] [pitch]");
			}
			Sample s = last;
			std::uint32_t moveMode = s.moveMode, flags = s.flags, direction = s.direction;
			bool          ok = detail::Number(w[0], s.ms) && detail::Number(w[1], s.x) && detail::Number(w[2], s.y) && detail::Number(w[3], s.z);
			ok = ok && (w.size() < 5 || detail::Number(w[4], s.headingDeg));
			ok = ok && (w.size() < 6 || detail::Number(w[5], s.speed));
			ok = ok && (w.size() < 7 || (detail::Number(w[6], moveMode, 16) && moveMode <= 0xFFFF));
			ok = ok && (w.size() < 8 || (detail::Number(w[7], flags, 16) && flags <= 0xFF));
			ok = ok && (w.size() < 9 || (detail::Number(w[8], direction) && direction <= 0xFF));
			ok = ok && (w.size() < 10 || detail::Number(w[9], s.pitchDeg));
			if (!ok) {
				return fail("a field is not a number");
			}
			if (!out.samples.empty() && s.ms < out.samples.back().ms) {
				return fail("its time is before the line before's");
			}
			s.moveMode = static_cast<std::uint16_t>(moveMode);
			s.flags = static_cast<std::uint8_t>(flags);
			s.direction = static_cast<std::uint8_t>(direction);
			out.samples.push_back(s);
			last = s;
		}
		if (out.samples.empty() && out.error.empty()) {
			out.error = "no samples";
		}
		return out;
	}

	// The sample to send a_ms into the playback: the newest whose time has come (the first before it begins). With
	// a_loop the time wraps at the last sample's; without, the last sample holds. nullopt for no samples.
	inline std::optional<Sample> At(const std::vector<Sample>& a_samples, std::uint64_t a_ms, bool a_loop)
	{
		if (a_samples.empty()) {
			return std::nullopt;
		}
		const std::uint64_t length = a_samples.back().ms;
		if (a_loop && length > 0) {
			a_ms %= length + 1;
		}
		std::size_t lo = 0, hi = a_samples.size();
		while (hi - lo > 1) {
			const auto mid = (lo + hi) / 2;
			if (a_samples[mid].ms <= a_ms) {
				lo = mid;
			} else {
				hi = mid;
			}
		}
		return a_samples[lo];
	}

	// Whether a playback without a loop has played its last sample.
	inline bool Done(const std::vector<Sample>& a_samples, std::uint64_t a_ms, bool a_loop)
	{
		return !a_loop && !a_samples.empty() && a_ms >= a_samples.back().ms;
	}
}
