#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

// The form IDs a co-save record holds. A plugin's form ID starts with the plugin's place in the load order, so with a mod
// added, removed or moved between a save and its load, a save's ID names another form here, or none. F4SE knows the load
// order the save was made with (ResolveFormID): each record's IDs go through it as the record is read, and what no plugin
// here has any more is left out. Kept free of the game so the tests can shift a load order.
namespace SavedIds
{
	// A save's ID to ours, none if its plugin is gone.
	using ToOurs = std::function<std::optional<std::uint32_t>(std::uint32_t)>;

	// a_id made ours: false (and 0) if it names nothing here. An ID made at runtime is the save's own and stays as it is.
	[[nodiscard]] inline bool Take(std::uint32_t& a_id, const ToOurs& a_toOurs)
	{
		if (a_id != 0 && (a_id >> 24) != 0xFF) {
			a_id = a_toOurs(a_id).value_or(0);
		}
		return a_id != 0;
	}

	// Each entry through a_take, which makes its IDs ours: those it says false of are left out. How many were.
	template <class Entry, class TakeEntry>
	std::size_t TakeEach(std::vector<Entry>& a_entries, TakeEntry a_take)
	{
		std::vector<Entry> ours;
		ours.reserve(a_entries.size());
		for (auto& entry : a_entries) {
			if (a_take(entry)) {
				ours.push_back(std::move(entry));
			}
		}
		const auto out = a_entries.size() - ours.size();
		a_entries = std::move(ours);
		return out;
	}
}
