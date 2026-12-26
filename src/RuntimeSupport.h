#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "GameVersions.h"

// What the F4SE beside a game offers, and the Address Library's table read exactly. Which versions there are, and what the
// plugin does in each, is GameVersions.h's. The game-side half (the lookups) is Runtime.h. No game needed.
namespace RuntimeSupport
{
	using GameVersions::Version;

	// The family of versions a game belongs to, in the order of CommonLibF4's runtime index (REX::FModule::Runtime) and of
	// the slots in REL::ID{ og, ng, ae }. Runtime.cpp checks the two agree.
	using Kind = GameVersions::Family;

	// F4SE hands versions over packed: major in the top byte, then minor, then 12 bits of build and 4 of sub.
	constexpr Version Unpack(std::uint32_t a_packed)
	{
		return { static_cast<std::uint16_t>((a_packed >> 24) & 0xFF), static_cast<std::uint16_t>((a_packed >> 16) & 0xFF),
			static_cast<std::uint16_t>((a_packed >> 4) & 0xFFF), static_cast<std::uint16_t>(a_packed & 0xF) };
	}

	constexpr std::string_view Name(Kind a_kind)
	{
		switch (a_kind) {
		case Kind::kOldGen:
			return "old-gen";
		case Kind::kNextGen:
			return "next-gen";
		default:
			return "Anniversary";
		}
	}

	// F4SE's task interface has AddTaskPermanent from F4SE 0.7.0 on. Its interface version does not say so: 0.6.23's is
	// 2 as well (F4SETaskInterface::kInterfaceVersion, with AddTask and AddUITask only), so calling AddTaskPermanent there
	// would jump through whatever follows its interface. Asked of F4SE's own version instead.
	constexpr bool HasPermanentTasks(const Version& a_f4se)
	{
		return a_f4se >= Version{ 0, 7, 0, 0 };
	}

	// One entry of F4SE's Address Library (format 0): an ID and its offset from the game's image, sorted by ID.
	struct Mapping
	{
		std::uint64_t id;
		std::uint64_t offset;
	};

	// The offset of a_id, or none when the table has no such ID. Exact: an ID missing from the middle of the table is
	// missing (the library's own lookup before the Dear-Modding fork handed back the next ID's offset), and 0 is never
	// an ID (it marks a runtime with no value in REL::ID{ og, ng, ae }).
	constexpr std::optional<std::uint64_t> Find(std::span<const Mapping> a_table, std::uint64_t a_id)
	{
		if (a_id == 0) {
			return std::nullopt;
		}
		const auto it = std::ranges::lower_bound(a_table, a_id, {}, &Mapping::id);
		if (it == a_table.end() || it->id != a_id) {
			return std::nullopt;
		}
		return it->offset;
	}
}
