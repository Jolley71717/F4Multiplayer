#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <unordered_set>
#include <vector>

// A big wave of enemies one game made at runtime (a mod's script places 40 to 80 at once): which of them get a place
// among the shared ones first when there are more than fit (SpawnPlaces.h), and which are sent at the full rate when many
// fight at once (NpcSync). Free of the game, for the tests.
namespace WaveOrder
{
	// Nobody in the same space: farther than anyone.
	inline constexpr float NOBODY = std::numeric_limits<float>::infinity();

	struct Item
	{
		float         distance = NOBODY;  // to the nearest player who counts
		std::uint32_t id = 0;
	};

	constexpr bool Nearer(const Item& a_left, const Item& a_right)
	{
		return a_left.distance != a_right.distance ? a_left.distance < a_right.distance : a_left.id < a_right.id;
	}

	// A distance that is no number (an engine position gone wrong) counts as nobody near: it would break the ordering.
	constexpr float Sane(float a_distance) { return a_distance >= 0.0f ? a_distance : NOBODY; }

	// Whether a scan offers its unshared ones nearest first: only while there are more of them than free places.
	constexpr bool Sorts(std::size_t a_unshared, std::size_t a_free) { return a_unshared > a_free; }

	// The fighting runtime NPCs one game runs that keep the full state rate (20 a second): those nearest a friend, whose
	// games draw them. The others go at every other tick (10 a second), as calm far ones always have, so a wave of 80 costs
	// about as much as 50. Only where it is and how it moves: its health, its death and hits go their own ways, at once.
	inline constexpr std::size_t FULL_RATE = 24;

	// The ids past the a_keep nearest. Empty when no more than those fight.
	inline std::unordered_set<std::uint32_t> Beyond(std::vector<Item>& a_fighting, std::size_t a_keep = FULL_RATE)
	{
		std::unordered_set<std::uint32_t> out;
		if (a_fighting.size() <= a_keep) {
			return out;
		}
		std::ranges::nth_element(a_fighting, a_fighting.begin() + static_cast<std::ptrdiff_t>(a_keep), Nearer);
		for (auto i = a_keep; i < a_fighting.size(); ++i) {
			out.insert(a_fighting[i].id);
		}
		return out;
	}
}
