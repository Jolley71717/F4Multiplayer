#pragma once

#include "RaidBook.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <utility>
#include <vector>

// What our game does with the settlers of somebody else's raid (common/RaidBook.h): in our world none of them may die.
//
// While the raid is underway they are shielded: essential through an override of ours, and never offered or taken over by our game. One it
// runs already is let go, so the raider's game has them all. One that died in it is hidden for as long as we are in the session: alive, enabled and in its job, but not
// seen, held where it stood and touching nothing. A settler of a raid of our own player's too, underway, is left alone: they came to
// fight it. Everything of ours comes off before a save, as the session ends, and as the settler is alive in the raider's world again.
//
// Kept free of the game so it can be tested: tests/RaidGuardTests.cpp.
namespace RaidGuard
{
	enum class Do : std::uint8_t
	{
		kLeave,   // nothing of ours on it
		kShield,  // may not die here
		kHide,    // died in the raider's world: gone from ours to the eye
	};

	class Book
	{
	public:
		// The session's word on the raids underway (Protocol::SettlementRunners::raids), in place of the one before. a_us: our player.
		void Raids(std::vector<RaidBook::Raid> a_raids, std::uint32_t a_us)
		{
			us = a_us;
			raids = std::move(a_raids);
		}

		// A death the session tells. Whether our copy may be killed for it (RaidBook::Kills). One that may not is hidden when it died in
		// raids of others alone, and stays as it is when ours is among them (our world knows its own dead), or when a raid underway has
		// it and the death was told as an ordinary one.
		bool Died(std::uint32_t a_settler, const std::vector<std::uint32_t>& a_raiders, std::uint32_t a_us)
		{
			us = a_us;
			const bool kills = RaidBook::Kills(a_raiders, raids, a_settler, us);
			if (kills || (!a_raiders.empty() && RaidBook::RealFor(a_raiders, us))) {
				dead.erase(a_settler);  // in a raid of ours too now, or for everybody
			} else if (!a_raiders.empty()) {
				dead.insert(a_settler);
			}
			return kills;
		}

		// Some game runs it: it is alive in the raider's world again (the server lets nobody run a raid's dead). Whether it was hidden.
		bool Alive(std::uint32_t a_settler) { return dead.erase(a_settler) > 0; }

		[[nodiscard]] Do Judge(std::uint32_t a_settler) const
		{
			bool another = false;
			for (const auto& raid : raids) {
				if (std::ranges::binary_search(raid.settlers, a_settler)) {
					if (raid.raider == us) {
						return Do::kLeave;
					}
					another = true;
				}
			}
			return dead.contains(a_settler) ? Do::kHide : another ? Do::kShield : Do::kLeave;
		}

		// No kill of the session's lands on it here, and our game doesn't offer to run it.
		[[nodiscard]] bool Spares(std::uint32_t a_settler) const { return Judge(a_settler) != Do::kLeave; }

		// A settler of a raid of our own player's, underway. Our game runs it and hands it to nobody: the others' games shield it, and would
		// not take it.
		[[nodiscard]] bool Ours(std::uint32_t a_settler) const
		{
			return std::ranges::any_of(raids, [&](const RaidBook::Raid& a_raid) { return a_raid.raider == us && std::ranges::binary_search(a_raid.settlers, a_settler); });
		}

		// All that Judge has something for.
		[[nodiscard]] std::map<std::uint32_t, Do> All() const
		{
			std::map<std::uint32_t, Do> out;
			const auto                  add = [&](std::uint32_t a_settler) {
				if (const auto what = Judge(a_settler); what != Do::kLeave) {
					out.emplace(a_settler, what);
				}
			};
			for (const auto& raid : raids) {
				for (const auto settler : raid.settlers) {
					add(settler);
				}
			}
			for (const auto settler : dead) {
				add(settler);
			}
			return out;
		}

		// Out of the session.
		void Clear() { *this = {}; }

	private:
		std::uint32_t               us = 0;
		std::vector<RaidBook::Raid> raids;
		std::set<std::uint32_t>     dead;  // in others' raids and not in ours
	};
}
