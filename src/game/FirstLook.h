#pragma once

// A container nobody has looked into yet has no inventory in the engine, not even an empty one. A placed reference gets its own as
// its cell loads only when its base holds something to roll: a leveled list, or a weapon or armor with mods to pick (+504D80, ID
// 2200961). Any other, an empty dresser or a new box, gets it the first time it is read (+4F6BB0, ID 2200760), which for a container
// is as a player opens it. Until then the host could not list it, and friends were shut out of it for as long as the host's player
// never opened it (Storage::Listing).
//
// So the host makes it as the engine would, from the base's own contents and with nothing rolled. One whose base holds something to
// roll is left to the engine: made here it would skip the roll every game shares (ItemRollHook.h).
namespace FirstLook
{
	// What an entry of the base's contents is, as far as it matters here.
	enum class Entry
	{
		kPlain,
		kRolled,  // a leveled list, or a weapon or armor, whose mods may be picked
	};

	// Whether the host makes the inventory now. a_entries: the base's contents.
	template <class Entries>
	[[nodiscard]] constexpr bool Makes(bool a_hasInventory, const Entries& a_entries)
	{
		if (a_hasInventory) {
			return false;
		}
		for (const auto entry : a_entries) {
			if (entry == Entry::kRolled) {
				return false;
			}
		}
		return true;
	}
}
