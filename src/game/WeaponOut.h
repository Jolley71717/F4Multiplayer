#pragma once

#include "game/DrawMatch.h"

#include <type_traits>
#include <utility>

// Whether an actor's weapon is out and not on its way to the holster (DrawMatch::Out): what our states, wire flags and
// waits have always meant by "drawn". Ask this, never CommonLibF4's GetWeaponMagicDrawn: that compares the 3-bit
// weaponState with >=, so its answer for a weapon being put away turns with the sign of the library's enum, which the
// change of library flipped (a test holds the source to it).
template <class T>
[[nodiscard]] bool WeaponOut(const T& a_actor)
{
	static_assert(std::is_base_of_v<RE::ActorState, T>);
	static_assert(std::to_underlying(RE::WEAPON_STATE::kDrawn) == std::to_underlying(DrawMatch::State::kDrawn));
	return DrawMatch::Out(static_cast<std::int32_t>(static_cast<const RE::ActorState&>(a_actor).weaponState));
}
