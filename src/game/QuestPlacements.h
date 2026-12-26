#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// Written by tools/questscan.ps1 -Placements from the game's own files: do not edit by hand.
// NOT GENERATED YET: the table is empty until the scan has run, and QuestPutBack moves nobody.
namespace QuestPlacements
{
	inline constexpr std::size_t MAX_ENDS = 12;

	struct Row
	{
		std::uint8_t                        file;  // StageRules::File
		std::uint32_t                       quest;
		std::uint16_t                       stage;
		std::uint32_t                       alias;       // of the quest: the NPC
		std::uint8_t                        markerFile;  // StageRules::File
		std::uint32_t                       marker;
		std::uint32_t                       cell;  // the interior the marker is in, in the marker's file
		std::array<std::uint16_t, MAX_ENDS> ends;  // later stages of the quest that move, free, kill or switch off the NPC (0: none more)
	};

	inline constexpr std::array<Row, 0> ROWS{};

	// How many rows the scan wrote.
	inline constexpr std::size_t SCANNED = 0;
}
