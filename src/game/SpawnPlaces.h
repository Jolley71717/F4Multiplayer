#pragma once

#include "Protocol.h"

#include <array>
#include <cstddef>
#include <cstdint>

// How many spawns a game shares at once, and the session holds (Protocol::Spawn). Three groups, each with places and a
// budget of its own, so none takes another's: what a fight brings and everything else, the host's game's settlers
// (SettlerSpawns.h), and power armor frames made during play (FrameShare.h). A game's own book (SpawnBook::Ours) and the
// server count by them. Free of the game, for the tests.
namespace SpawnPlaces
{
	enum class Group : std::uint8_t
	{
		kFight,
		kSettler,
		kFrame,
	};
	inline constexpr std::size_t GROUPS = 3;

	[[nodiscard]] constexpr std::size_t IndexOf(Group a_group) { return static_cast<std::size_t>(a_group); }

	[[nodiscard]] constexpr Group GroupOf(Protocol::SpawnKind a_kind)
	{
		return a_kind == Protocol::SpawnKind::kSettler ? Group::kSettler : a_kind == Protocol::SpawnKind::kFrame ? Group::kFrame : Group::kFight;
	}

	struct Limit
	{
		std::size_t game = 0;     // one game shares at once
		std::size_t session = 0;  // all of them together
		double      perSecond = 2.0;  // once a game has used up a burst of all its places
	};

	// The settlers' places are the session's, whoever runs the settlements, first come. A game may share all its group's places at once
	// (a settlement or a hangar loading in), then so many a second: each is a copy placed in every other game. A fight's
	// 96 hold a wave of 40 to 80 enemies a mod's script places at once, two games' waves fit in the session, and a second
	// wave right after the first is shared at 8 a second.
	inline constexpr std::array<Limit, GROUPS> LIMITS{ {
		{ Protocol::MAX_SPAWNS_PER_PLAYER, 192, 8.0 },
		{ Protocol::MAX_SETTLER_SPAWNS_PER_PLAYER, Protocol::MAX_SETTLER_SPAWNS_PER_PLAYER },
		{ Protocol::MAX_FRAME_SPAWNS_PER_PLAYER, 128 },
	} };

	[[nodiscard]] constexpr const Limit& LimitOf(Group a_group) { return LIMITS[IndexOf(a_group)]; }

	// Friends' spawns there can be at once: what a game's book of them has room for.
	[[nodiscard]] constexpr std::size_t InSession()
	{
		std::size_t all = 0;
		for (const auto& limit : LIMITS) {
			all += limit.session;
		}
		return all;
	}

	struct Held
	{
		std::array<std::size_t, GROUPS> game{};
		std::array<std::size_t, GROUPS> session{};

		constexpr void Add(Group a_group, bool a_theirs)
		{
			++session[IndexOf(a_group)];
			game[IndexOf(a_group)] += a_theirs ? 1 : 0;
		}
	};

	// Whether the session has no place left for one more of that group, though the game that asks has.
	[[nodiscard]] constexpr bool SessionFull(Group a_group, const Held& a_held)
	{
		const auto& limit = LimitOf(a_group);
		return a_held.game[IndexOf(a_group)] < limit.game && a_held.session[IndexOf(a_group)] >= limit.session;
	}

	// Whether one more of that group has a place beside what is held.
	[[nodiscard]] constexpr bool Room(Group a_group, const Held& a_held)
	{
		const auto& limit = LimitOf(a_group);
		return a_held.game[IndexOf(a_group)] < limit.game && a_held.session[IndexOf(a_group)] < limit.session;
	}
}
