#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>

// Why a piece somebody built is not in the other game: each refusal leaves a line in the log of the game that refuses, so one
// report from a player says which it was. One line for each reason and workbench at a time (Gate), or a settlement's hundred
// pieces would fill the log. No game code, so it can be tested (tests/PieceRefusalsTests.cpp).
namespace PieceRefusals
{
	using Clock = std::chrono::steady_clock;

	enum class Why : std::uint8_t
	{
		// In the builder's game: not told to the others.
		kCopyHere,     // it passes for a copy of a friend's piece
		kDropHere,     // it passes for a copy of a friend's dropped item
		kRuntimeBase,  // its object was made at runtime, and no other game has it
		kNoWireShape,  // a wire still being strung, or of a shape no friend's game takes
		// In a friend's game: no copy made.
		kWaits,    // its workbench or its cell isn't loaded here: made once it is
		kReach,    // no workbench here, or out of its reach
		kObject,   // an object this game lacks, or workshop mode doesn't build
		kFrame,    // a power armor frame, shared elsewhere
		kOurs,     // a piece of our own, the same object, stands there
		kTwin,     // another friend's copy, the same object, stands there
		kNotMade,  // the engine made none
	};

	[[nodiscard]] constexpr const char* Name(Why a_why)
	{
		switch (a_why) {
		case Why::kCopyHere:
			return "it passes for a copy of a friend's piece here";
		case Why::kDropHere:
			return "it passes for a copy of a friend's dropped item here";
		case Why::kRuntimeBase:
			return "its object was made at runtime, no other game has it";
		case Why::kNoWireShape:
			return "a wire still being strung, or of a shape no friend's game takes";
		case Why::kWaits:
			return "its workbench or its cell isn't loaded here: it waits for it";
		case Why::kReach:
			return "no workbench of that number here, or the piece is out of its reach";
		case Why::kObject:
			return "its object isn't in this game, or is nothing workshop mode builds";
		case Why::kFrame:
			return "a power armor frame, shared another way";
		case Why::kOurs:
			return "a piece of our own, the same object, stands at the spot";
		case Why::kTwin:
			return "another friend's copy, the same object, stands at the spot";
		case Why::kNotMade:
			return "the engine made no reference";
		}
		return "?";
	}

	class Gate
	{
	public:
		static constexpr auto        AGAIN = std::chrono::seconds(60);
		static constexpr std::size_t MAX_KEPT = 256;

		// Whether to say it now, and how many of the same reason and workbench went unsaid since the last line. None: not now.
		[[nodiscard]] std::optional<std::uint32_t> Say(Why a_why, std::uint32_t a_bench, Clock::time_point a_now)
		{
			const std::pair key{ a_why, a_bench };
			const auto      it = lines.find(key);
			if (it == lines.end()) {
				if (lines.size() >= MAX_KEPT) {
					std::erase_if(lines, [&](const auto& a_line) { return a_now - a_line.second.at >= AGAIN; });
					if (lines.size() >= MAX_KEPT) {
						return std::nullopt;
					}
				}
				lines.emplace(key, Line{ a_now, 0 });
				return 0;
			}
			if (a_now - it->second.at < AGAIN) {
				++it->second.unsaid;
				return std::nullopt;
			}
			it->second.at = a_now;
			return std::exchange(it->second.unsaid, 0);
		}

	private:
		struct Line
		{
			Clock::time_point at;
			std::uint32_t     unsaid = 0;
		};
		std::map<std::pair<Why, std::uint32_t>, Line> lines;
	};
}
