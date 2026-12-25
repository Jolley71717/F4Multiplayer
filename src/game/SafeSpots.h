#pragma once

#include "Protocol.h"
#include "game/SafeSpot.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

// The last safe spot, the game's side (docs/DESIGN.md, "The whole group down"; the rules are src/game/SafeSpot.h): the way our
// player walks is kept, with them down it is looked along again by the engine's own casts, and they are put at the spot the
// server names. Main thread.
namespace SafeSpots
{
	// Each frame our player is up in a session, or lies waiting (a_up false: they may still slide or fly): the way kept.
	void Walk(RE::PlayerCharacter* a_player, SafeSpot::Clock::time_point a_now, bool a_up);
	// Down: where our player lies, and the spot to start again from. None: not known yet, ask again next frame.
	[[nodiscard]] std::optional<Protocol::GroupDown> Offer(RE::PlayerCharacter* a_player, std::uint32_t a_number);
	// The interior cell or the worldspace our player is in.
	[[nodiscard]] std::optional<SafeSpot::Place> PlaceOf(RE::PlayerCharacter* a_player);
	// Whether the ground at a place is loaded here, so our player can be put there.
	[[nodiscard]] bool Loaded(RE::PlayerCharacter* a_player, const SafeSpot::Point& a_at);
	// Whether our player could go straight to a_at now: nothing stands in the way of their body, and there is ground there. For
	// the few steps two friends take to each other (Together.cpp).
	[[nodiscard]] bool WayTo(RE::PlayerCharacter* a_player, const SafeSpot::Point& a_at);
	// Our player, still down, is to lie at a_at. MoveFrame does it, each frame until it says they are there.
	void Move(const SafeSpot::Point& a_at, float a_heading);
	bool MoveFrame(RE::PlayerCharacter* a_player, SafeSpot::Clock::time_point a_now);
	void StopMove();
	// Places kept (dev channel).
	[[nodiscard]] std::size_t Kept();
	// Another world (a load, a new game), or no way leads there from here (a new start).
	void Clear();
}
