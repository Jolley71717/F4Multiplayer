#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

// Which references are our copies of friends' pieces, asked by a reference's ID on any thread (WorkshopSync::IsCopy). The ID of
// a copy that was deleted goes to the next reference the game makes (UsedIds.h), and not only we delete one: a destruction stage
// of our own game's does too. So a row counts only for the reference it was made for. Its handle alone can't say so: a copy
// whose cell unloads is freed and made again from the cell's record as its cell loads, with a new handle under the same ID
// (WorkshopApply::SameCopy). So one with another handle is the copy still if it is of the same object, until we look at our
// copies next and take its new handle (Renewed), but never once the copy was seen deleted (Gone), nor for a piece our player
// has just placed (Placed). Not locked: WorkshopSync keeps it under copyIdsLock. Kept free of the game so it can be tested.
namespace CopyIds
{
	// What an ID names now.
	struct Now
	{
		std::uint32_t handle = 0;  // 0: it has none any more (it is being let go)
		std::uint32_t base = 0;
	};

	class Book
	{
	public:
		// A copy made, found or adopted. Whether the ID was another reference's in our book: what is kept beside it is that one's.
		bool Note(std::uint32_t a_id, Now a_copy)
		{
			const auto it = rows.find(a_id);
			const bool another = it != rows.end() && !IsIt(it->second, a_copy);
			rows[a_id] = Row{ a_copy.handle, a_copy.base, false };
			return another;
		}

		// Found again under its ID, its cell loaded again.
		void Renewed(std::uint32_t a_id, std::uint32_t a_handle)
		{
			if (const auto it = rows.find(a_id); it != rows.end() && !it->second.gone) {
				it->second.handle = a_handle;
			}
		}

		// The copy with that handle was seen deleted, whoever did it.
		void Gone(std::uint32_t a_id, std::uint32_t a_handle)
		{
			if (const auto it = rows.find(a_id); it != rows.end() && it->second.handle == a_handle) {
				it->second.gone = true;
			}
		}

		// Our player placed this piece: no copy, whatever had its ID. Whether a copy's row went.
		bool Placed(std::uint32_t a_id, std::uint32_t a_handle)
		{
			const auto it = rows.find(a_id);
			if (it == rows.end() || a_handle == 0 || it->second.handle == a_handle) {
				return false;
			}
			rows.erase(it);
			return true;
		}

		// The copy is kept no more. False when the row is another's by now: that one stays.
		bool Forget(std::uint32_t a_id, std::uint32_t a_handle)
		{
			const auto it = rows.find(a_id);
			if (it == rows.end() || it->second.handle != a_handle) {
				return false;
			}
			rows.erase(it);
			return true;
		}

		[[nodiscard]] bool Is(std::uint32_t a_id, Now a_now) const
		{
			const auto it = rows.find(a_id);
			return it != rows.end() && IsIt(it->second, a_now);
		}

		// Whether a copy had the ID, for one that names no reference now (its cell unloaded).
		[[nodiscard]] bool Has(std::uint32_t a_id) const { return rows.contains(a_id); }

		[[nodiscard]] std::vector<std::uint32_t> Ids() const
		{
			std::vector<std::uint32_t> ids;
			ids.reserve(rows.size());
			for (const auto& [id, row] : rows) {
				ids.push_back(id);
			}
			return ids;
		}

		[[nodiscard]] std::size_t Size() const { return rows.size(); }
		void                      Clear() { rows.clear(); }

	private:
		struct Row
		{
			std::uint32_t handle = 0;
			std::uint32_t base = 0;
			bool          gone = false;
		};

		static bool IsIt(const Row& a_row, Now a_now)
		{
			if (a_now.handle == 0 || a_now.handle == a_row.handle) {
				return true;
			}
			return !a_row.gone && a_row.base != 0 && a_now.base == a_row.base;
		}

		std::unordered_map<std::uint32_t, Row> rows;
	};
}
