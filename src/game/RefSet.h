#pragma once

#include <cstddef>
#include <cstdint>
#include <set>
#include <unordered_map>

// References remembered by their ID and their handle. The ID of one made at run time goes to the next reference made once
// it is gone (1.11.240: freed by +2E6BA0, ID 2192310, handed out again last freed first by +2E6C40, ID 2192311), and a
// load frees every one the save doesn't have. By its ID alone, another piece or item would be taken for the one we
// remembered. The engine gives each reference its own handle. Kept free of the game so it can be tested.
class RefSet
{
public:
	void Add(std::uint32_t a_id, std::uint32_t a_handle) { rows[a_id] = a_handle; }

	// Whether the reference with that ID and handle is one remembered. a_handle 0: there is none with that ID now.
	[[nodiscard]] bool Has(std::uint32_t a_id, std::uint32_t a_handle) const
	{
		const auto it = rows.find(a_id);
		return it != rows.end() && a_handle != 0 && it->second == a_handle;
	}

	// The IDs that still name what was remembered, or nothing at all: a_handleOf(id) gives the handle of the reference
	// that has it now, 0 for none. One another reference has now is forgotten.
	template <class HandleOf>
	std::set<std::uint32_t> Ids(HandleOf&& a_handleOf)
	{
		std::set<std::uint32_t> ids;
		std::erase_if(rows, [&](const auto& a_row) {
			const std::uint32_t now = a_handleOf(a_row.first);
			if (now != 0 && now != a_row.second) {
				return true;
			}
			ids.insert(a_row.first);
			return false;
		});
		return ids;
	}

	void                      Forget(std::uint32_t a_id) { rows.erase(a_id); }
	void                      Clear() { rows.clear(); }
	[[nodiscard]] std::size_t Size() const { return rows.size(); }
	[[nodiscard]] bool        Empty() const { return rows.empty(); }

private:
	std::unordered_map<std::uint32_t, std::uint32_t> rows;  // ID -> handle
};
