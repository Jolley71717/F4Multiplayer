#pragma once

#include "Protocol.h"

#include <cstdint>

// The ID of a reference the game made at run time (0xFF......) is not that reference's for good. As one is torn down
// (TESForm's teardown, 1.11.240 +312680, ID 2193111, through +2E6BA0, ID 2192310) its ID goes on a stack, and the next
// reference made takes the ID freed last (+2E6C40, ID 2192311): a creature made right after another was deleted can
// have its number. What we keep about one by its ID alone would then be told of the other, so the handle is kept too:
// the engine gives a new reference a new one. Kept free of the game so it can be tested.
namespace UsedIds
{
	struct Reference
	{
		std::uint32_t id = 0;
		std::uint32_t handle = 0;  // 0 for a plugin's: its ID is its own for good, while its handle may change as it unloads

		friend constexpr bool operator==(const Reference&, const Reference&) = default;
	};

	constexpr Reference Of(std::uint32_t a_id, std::uint32_t a_handle)
	{
		return { a_id, Protocol::IsSpawnRef(a_id) ? a_handle : 0 };
	}
}
