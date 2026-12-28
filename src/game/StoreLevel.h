#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// How much a settler's store sells (StoreLinks.h is the game's side).
//
// WorkshopParentScript.SetVendorData gives a settler with a store's job two things: the store type's vendor faction, and a link
// to one of the settlement's chests for each level up to the store's own (the keywords of VendorContainerKeywords in turn; the
// chests from WorkshopScript.GetVendorContainersByType). The barter menu sells what the faction's chest and the linked ones
// hold. A friend's game was told the faction alone, so its settler sold the faction's chest and no more, whatever the level.
//
// So the game whose scripts gave the job also tells how many of those links its settler has, and the others link theirs to as
// many of their own chests of that type. What is in them stays each player's own.
//
// Pure, so it can be tested without the game: tests/StoreLevelTests.cpp.
namespace StoreLevel
{
	// The game has three levels. More than a mod would add is taken for no count at all.
	inline constexpr std::size_t MAX_CHESTS = 8;

	[[nodiscard]] constexpr std::size_t Sane(std::size_t a_count) { return a_count <= MAX_CHESTS ? a_count : 0; }

	// A plugin's settler: the count goes in its vendor list's `level` (Protocol::NpcIdentity), which nothing reads without a roll.
	// A recruited settler's list holds all its factions, and its level is its own: there the count goes in the store faction's
	// rank, above any rank a faction has. A game that doesn't know this (0.42.0 and before) puts its copy in at that rank, which is
	// the same store to it. It is not done for a plugin's settler: such a game would take one its own save has in the store for
	// one we put there, and take it out as the session ends.
	inline constexpr int RANK_BASE = 100;

	[[nodiscard]] constexpr std::int8_t RankOf(std::size_t a_count) { return static_cast<std::int8_t>(Sane(a_count) ? RANK_BASE + static_cast<int>(a_count) : 0); }
	[[nodiscard]] constexpr std::size_t CountOf(std::int8_t a_rank) { return a_rank > RANK_BASE ? Sane(static_cast<std::size_t>(a_rank - RANK_BASE)) : 0; }
	// The rank a faction is put on at: a count is none.
	[[nodiscard]] constexpr std::int8_t PlainRank(std::int8_t a_rank) { return CountOf(a_rank) != 0 ? std::int8_t{ 0 } : a_rank; }

	// How many levels an NPC is linked to (a_links: what it links to under each level's keyword in turn, 0 for nothing).
	[[nodiscard]] inline std::size_t Linked(std::span<const std::uint32_t> a_links)
	{
		return Sane(static_cast<std::size_t>(std::ranges::find(a_links, 0u) - a_links.begin()));
	}

	struct Change
	{
		std::size_t   level = 0;
		std::uint32_t chest = 0;  // 0: the link is taken off

		bool operator==(const Change&) const = default;
	};

	// What to change so our NPC is linked to the first a_count of a_chests. a_links as above; a_given: what we linked it to
	// ourselves, by level (it may be shorter). An NPC with a link that isn't ours (our own scripts gave it a store, or its plugin
	// did) keeps all of those, and only ours are taken off.
	[[nodiscard]] inline std::vector<Change> Changes(std::span<const std::uint32_t> a_links, std::span<const std::uint32_t> a_given, std::span<const std::uint32_t> a_chests, std::size_t a_count)
	{
		const auto ours = [&](std::size_t a_level) { return a_level < a_given.size() && a_given[a_level] != 0 && a_given[a_level] == a_links[a_level]; };
		bool       others = false;
		for (std::size_t i = 0; i < a_links.size(); ++i) {
			others = others || (a_links[i] != 0 && !ours(i));
		}
		std::vector<Change> out;
		for (std::size_t i = 0; i < a_links.size(); ++i) {
			const auto want = !others && i < a_count && i < a_chests.size() ? a_chests[i] : 0u;
			if (want != a_links[i] && (want != 0 || ours(i))) {
				out.push_back({ i, want });
			}
		}
		return out;
	}
}
