#pragma once

#include "game/PlacePickRules.h"

#include <cstdint>
#include <vector>

// Has the game fill a reference alias from its place with one marker of that place, the friend's, whether it is loaded here or not
// (PlacePickRules.h has what was read). For a friend's job started here (RadiantSync). Main thread only.
namespace PlacePick
{
	bool Install();

	// The hook is in: without it nothing is asked of the place.
	bool Usable();

	// Whether the place has the reference in its own lists, as one of the kind a_alias asks for (an alias filled from a place).
	bool Listed(const RE::BGSLocation* a_place, const RE::BGSRefAlias* a_alias, std::uint32_t a_ref);

	struct Want
	{
		const RE::BGSRefAlias* alias = nullptr;
		std::uint32_t          ref = 0;
		bool                   only = true;  // that one or none (RadiantRules::Take)
	};

	// While it lives, each of these aliases gets its reference when the game fills it from its place. Every other alias, of this
	// quest or another, is filled as ever.
	class Scope
	{
	public:
		explicit Scope(std::vector<Want> a_wants);
		~Scope();
		Scope(const Scope&) = delete;
		Scope& operator=(const Scope&) = delete;
	};
}
