#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

// The friend's marker of a place, taken as the game itself takes one (PlacePick). Free of the game, so it can be tested.
//
// Read from Fallout4.exe 1.11.240. A reference alias filled from a location alias (BGSRefAlias fill type 2, +675D60, ID 2207851) asks
// the location for its references of one kind (+67AD80, ID 2207884, called at +6762D3 and nowhere else). That goes through the
// location's own two lists: the one of the game's files (specialRefs, BGSLocation+80) and the one of the references made since
// (newSpecialRefs, +D0). Both hold form IDs, loaded or not. It leaves out what is reserved, disabled or deleted unless the
// alias allows it, and copies the rest to a list of the fill's own. The fill then takes one of that list by chance
// (+67632F). It looks that one up by its form ID (+67641B), and when it is not in memory it makes a reference (+6764B1) with that same
// form ID, as it does for every pick of its own in a place that is not loaded.
//
// That reference is a stand-in. It has the temporary flag (0x4000), and a form with it isn't put into the game's list of forms when it
// gets its ID (SetFormID, +3135D0, ID 2193151), so nothing finds it by its ID. The alias holds it all the same. The game changes it for
// the real one by itself, soon after the start and wherever the player is: the start queues a task (+66E340, ID 2207784) that reads
// the real reference from the plugin, and at its end (+673C00, ID 2207833) each stand-in's alias gets the real one, or is emptied if
// there is none. A save made in between keeps the stand-in as one (+67A080, ID 2207878), and the load makes it again and queues the
// same task (+66CA40, ID 2207767).
//
// So with that list cut to the friend's marker, the game takes that very one, loaded or not, by its own way and under its own
// checks. Nothing the rest of the game reads is changed.
namespace PlacePickRules
{
	// +67AD80 is called at +6762D3, this far into +675D60.
	inline constexpr std::uint64_t  FILL_REF = 2207851;
	inline constexpr std::uint64_t  FIND = 2207884;
	inline constexpr std::uintptr_t FIND_CALL = 0x573;

	// One reference of a place (BGSLocation::specialRefs, and the list a fill collects).
	struct PlaceRef
	{
		const void*   kind = nullptr;  // 00: its BGSLocationRefType
		std::uint32_t ref = 0;         // 08
		std::uint32_t space = 0;       // 0C
		std::uint64_t cell = 0;        // 10
	};
	static_assert(sizeof(PlaceRef) == 0x18 && offsetof(PlaceRef, ref) == 0x08);

	// One made since (BGSLocation::newSpecialRefs).
	struct NewPlaceRef
	{
		const void*   kind = nullptr;  // 00
		std::uint32_t ref = 0;         // 08
		std::uint32_t pad0C = 0;       // 0C
	};
	static_assert(sizeof(NewPlaceRef) == 0x10 && offsetof(NewPlaceRef, ref) == 0x08);

	// Whether the place has the reference, as one of that kind.
	constexpr bool Listed(std::span<const PlaceRef> a_filed, std::span<const NewPlaceRef> a_new, const void* a_kind, std::uint32_t a_ref)
	{
		if (!a_kind || a_ref == 0) {
			return false;
		}
		for (const auto& entry : a_filed) {
			if (entry.kind == a_kind && entry.ref == a_ref) {
				return true;
			}
		}
		for (const auto& entry : a_new) {
			if (entry.kind == a_kind && entry.ref == a_ref) {
				return true;
			}
		}
		return false;
	}

	// The list a fill collected for an alias the friend's picks say nothing of, without the references that are theirs for others of
	// the same quest: an alias filled earlier would else take one, and two would hold the same. Left whole when nothing else is
	// in it. How many are left.
	constexpr std::uint32_t LeaveOut(std::span<PlaceRef> a_found, std::span<const std::uint32_t> a_theirs)
	{
		const auto taken = [&](const PlaceRef& a_entry) { return std::ranges::find(a_theirs, a_entry.ref) != a_theirs.end(); };
		if (std::ranges::all_of(a_found, taken)) {
			return static_cast<std::uint32_t>(a_found.size());
		}
		std::uint32_t kept = 0;
		for (std::size_t k = 0; k < a_found.size(); ++k) {
			if (!taken(a_found[k])) {
				a_found[kept++] = PlaceRef{ a_found[k] };
			}
		}
		return kept;
	}

	// The list a fill collected, cut to one reference: it goes first, and how many are left is returned. None when the
	// game's own checks left it out (another quest holds it): the alias then stays empty, and the start is refused as for any
	// place that is taken. With a_only false the list is then left whole, and the game takes one of its own choosing.
	constexpr std::uint32_t CutTo(std::span<PlaceRef> a_found, std::uint32_t a_ref, bool a_only)
	{
		for (auto& entry : a_found) {
			if (entry.ref == a_ref) {
				a_found.front() = PlaceRef{ entry };
				return 1;
			}
		}
		return a_only ? 0 : static_cast<std::uint32_t>(a_found.size());
	}
}
