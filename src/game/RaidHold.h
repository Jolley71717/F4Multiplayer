#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <string_view>

// Nuka-World's raids on a settlement, and whose it is meanwhile (docs/DESIGN.md, "A settlement under a raid").
//
// A raider boss's player can raid a settlement they own themselves. The raid takes it from them as it begins (the workbench has no
// owner any more) and gives it back only at the end, if it becomes an outpost. To the session that would be a settlement lost: a
// friend who owns the same place would become its runner as soon as nobody stood there, the player's pieces would leave the
// session, and the shared storage would close, all of it to be turned round again an hour later. So while the raid goes on, the
// raider's game goes on naming the settlement as theirs, and nothing changes hands before it is over.
//
// Read from the raid's own quest every time and kept nowhere, so a save loaded in the middle says the same. Kept free of the game
// so it can be tested: tests/RaidHoldTests.cpp.
namespace RaidHold
{
	// The script every raid's own extends, and what it holds: the alias of the raided workbench, and whether the settlement was the
	// player's as the raid was agreed. A raid is known by these, so one another plugin makes out of the same script is one too.
	inline constexpr std::string_view SCRIPT = "DLC04:DLC04RaidParentScript";
	inline constexpr std::string_view WORKSHOP = "Workshop";
	inline constexpr std::string_view WAS_OWNED = "bLocationPlayerOwned";

	// The raid takes the settlement from the player at BEGUN (the stage is marked done before its script clears the owner), and
	// every way out ends at OVER: an outpost (the player owns it again well before), a vassal or a failure (nobody's).
	inline constexpr std::uint16_t BEGUN = 20;
	inline constexpr std::uint16_t OVER = 1000;

	// A raid's quest as it is now.
	struct Raid
	{
		std::uint32_t bench = 0;  // the raided workbench (0: can't be read)
		bool          running = false;
		bool          begun = false;
		bool          over = false;
		bool          wasOwned = false;  // the settlement was the player's before it: one that wasn't is no more theirs for the raid
	};

	[[nodiscard]] constexpr bool Underway(const Raid& a_raid) { return a_raid.running && a_raid.begun && !a_raid.over; }

	[[nodiscard]] constexpr bool Holds(const Raid& a_raid, std::uint32_t a_bench)
	{
		return a_bench != 0 && a_raid.bench == a_bench && a_raid.wasOwned && Underway(a_raid);
	}

	// Whether the settlement counts as the player's: its workbench's owner says so, or a raid of theirs on it goes on.
	[[nodiscard]] constexpr bool Owns(bool a_ownerIsPlayer, std::uint32_t a_bench, std::span<const Raid> a_raids)
	{
		return a_ownerIsPlayer || std::ranges::any_of(a_raids, [&](const Raid& a_raid) { return Holds(a_raid, a_bench); });
	}
}
