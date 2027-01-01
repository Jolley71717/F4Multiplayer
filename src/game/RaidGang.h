#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <utility>

// The gang of a Nuka-World raid, seen by friends before the fight (docs/DESIGN.md, "A raid's gang before the fight").
//
// As a raid is agreed, its quest makes the gang, its spokesperson and the defenders a settlement hires, and they stand about until
// the player gives the word. They are our game's own references, calm, so no rule of Spawns shared them before the first shot: a
// friend beside the raider saw nobody, and then a fight out of nowhere.
//
// So whoever a raid of our player's made is shared from the moment it stands, calm or fighting, as a plain spawn: it names no quest, as
// a friend's own raid may run the same one, and their gang must never be taken for ours. Found by the aliases that made it, never by
// IDs, so a raid another plugin builds on the same script counts too. One shared keeps its one spawn into the fight.
//
// Pure, so it can be tested without the game: tests/RaidGangTests.cpp.
namespace RaidGang
{
	// How many calm ones a game shares at once, its spokespersons beside them: the game's own raids make up to seven.
	inline constexpr std::size_t MAX_CALM = 16;

	struct Facts
	{
		bool ours = false;          // made by an alias of a raid of our player's that is underway
		bool spokesperson = false;  // ... an alias for one alone (the gang and the defenders are collections)
		bool fights = false;        // in combat, or hostile to our player
	};

	enum class Verdict : std::uint8_t
	{
		kNo,     // no raid's: the other rules decide
		kShare,  // shared, a plain spawn
		kWait,   // calm, and MAX_CALM are shared already: not now (said once)
	};

	// The calm ones shared now, by our game's IDs.
	class Calm
	{
	public:
		// a_shares(id): whether our book has it reported still (SpawnBook::Ours::Shares). The spokesperson, whom the raid turns on, never
		// waits, nor does one that fights, nor one that has its place.
		template <class Shares>
		[[nodiscard]] Verdict Look(std::uint32_t a_local, const Facts& a_facts, Shares&& a_shares)
		{
			std::erase_if(shared, [&](std::uint32_t a_id) { return !a_shares(a_id); });
			if (!a_facts.ours) {
				return Verdict::kNo;
			}
			const bool place = a_facts.spokesperson || a_facts.fights || shared.contains(a_local) || shared.size() < MAX_CALM;
			return place ? Verdict::kShare : Verdict::kWait;
		}

		// It was reported.
		void Reported(std::uint32_t a_local, const Facts& a_facts)
		{
			if (a_facts.ours && !a_facts.spokesperson && !a_facts.fights) {
				shared.insert(a_local);
			}
		}

		// Another reference has its ID now.
		void Forget(std::uint32_t a_local) { shared.erase(a_local); }

		void Clear() { shared.clear(); }

		[[nodiscard]] std::size_t Size() const { return shared.size(); }

	private:
		std::unordered_set<std::uint32_t> shared;
	};
}
