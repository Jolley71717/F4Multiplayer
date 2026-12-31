#pragma once

// F4MPBot's quest stage flags, read, and when each stage is due (no game or network dependency: tests/QuestArgsTests.cpp).
//
//   --quest QUESTHEX:STAGE   reports this quest stage once welcomed. Given again, another one after it, in the order given:
//                            a player who does a quest's steps one by one, a lower one after a higher one too
//   --quest-gap SECONDS      the time between two of them (5 unless given; a part of a second is fine)
//
// They are reported live, as a game reports what its player just did.

#include "Protocol.h"

#include <charconv>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace QuestArgs
{
	using Clock = std::chrono::steady_clock;

	inline constexpr double DEFAULT_GAP = 5.0;
	inline constexpr double MAX_GAP = 3600.0;

	// --quest's value.
	inline std::optional<Protocol::QuestStage> ParseStage(std::string_view a_value)
	{
		if (a_value.starts_with("0x") || a_value.starts_with("0X")) {
			a_value.remove_prefix(2);
		}
		const auto colon = a_value.find(':');
		if (colon == std::string_view::npos || colon == 0 || colon > 8) {
			return std::nullopt;
		}
		const auto           end = a_value.data() + a_value.size();
		const auto           mid = a_value.data() + colon;
		Protocol::QuestStage stage;
		const auto [questEnd, questError] = std::from_chars(a_value.data(), mid, stage.quest, 16);
		const auto [stageEnd, stageError] = std::from_chars(mid + 1, end, stage.stage);
		if (questError != std::errc{} || questEnd != mid || stage.quest == 0 || stageError != std::errc{} || stageEnd != end) {
			return std::nullopt;
		}
		return stage;
	}

	// --quest-gap's value, in seconds.
	inline std::optional<double> ParseGap(std::string_view a_value)
	{
		double     gap = 0;
		const auto end = a_value.data() + a_value.size();
		const auto [read, error] = std::from_chars(a_value.data(), end, gap);
		if (error != std::errc{} || read != end || !(gap >= 0.0 && gap <= MAX_GAP)) {
			return std::nullopt;
		}
		return gap;
	}

	// The stages in the order given: the first is due at once, each of the others a gap after the one before it went.
	class Schedule
	{
	public:
		void Add(const Protocol::QuestStage& a_stage) { stages.push_back(a_stage); }
		void SetGap(double a_seconds) { gap = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(a_seconds)); }

		// Welcomed into a session, the first time or again: from the first stage on.
		void Begin(Clock::time_point a_now)
		{
			next = 0;
			due = a_now;
		}
		// The stage to report now, once each.
		std::optional<Protocol::QuestStage> Take(Clock::time_point a_now)
		{
			if (next >= stages.size() || a_now < due) {
				return std::nullopt;
			}
			due = a_now + gap;
			return stages[next++];
		}

	private:
		std::vector<Protocol::QuestStage> stages;
		std::size_t                       next = 0;
		Clock::duration                   gap = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(DEFAULT_GAP));
		Clock::time_point                 due{};
	};
}
