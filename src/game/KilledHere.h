#pragma once

#include "game/CopyKill.h"
#include "game/UsedIds.h"

#include <cstddef>
#include <cstdint>
#include <unordered_map>

// Runtime creatures our game killed because another game said they died there (Spawns). Kept free of the game so it can
// be tested.
namespace Spawns
{
	// The creatures killed here for another game's report, until their death event comes: that death is not reported back.
	// One whose kill was given up on (it still stands), or whose reference is gone, is taken off, and one that has the ID
	// of another killed so is not it.
	class KilledHereBook
	{
	public:
		static constexpr std::size_t MAX = 256;

		void Add(UsedIds::Reference a_ref)
		{
			if (rows.size() >= MAX && !rows.contains(a_ref.id)) {
				rows.clear();
			}
			rows[a_ref.id] = a_ref.handle;
		}

		// a_ref's handle is 0 when the reference is gone already as its death is looked at: known by its ID then.
		[[nodiscard]] bool Is(UsedIds::Reference a_ref) const
		{
			const auto it = rows.find(a_ref.id);
			return it != rows.end() && (a_ref.handle == 0 || it->second == a_ref.handle);
		}

		// Its death came: whether the kill was ours. Off the list either way.
		bool Take(UsedIds::Reference a_ref)
		{
			const bool ours = Is(a_ref);
			rows.erase(a_ref.id);
			return ours;
		}

		// The kill of a_ref was judged (CopyKill::Book): given up on, or its reference is gone, no death of that kill comes any
		// more. One it still has is another's, or of another cause, and is reported as any.
		void Judged(std::uint32_t a_id, CopyKill::Verdict a_verdict, bool a_there)
		{
			if (a_verdict == CopyKill::Verdict::kGiveUp || !a_there) {
				rows.erase(a_id);
			}
		}

		[[nodiscard]] std::size_t Size() const { return rows.size(); }

		void Clear() { rows.clear(); }

	private:
		std::unordered_map<std::uint32_t, std::uint32_t> rows;  // ID -> handle
	};
}
