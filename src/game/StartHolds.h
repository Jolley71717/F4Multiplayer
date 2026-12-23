#pragma once

#include <cstddef>
#include <cstdint>

namespace RE
{
	class Actor;
	class BGSLocation;
}

// The game's side of StartHold.h: an NPC made still and put back, and the places quests start at. Main thread.
namespace StartHolds
{
	// Its AI off, a ghost, hostile to nobody, out of its fight. Nothing for one still already by us.
	void Still(RE::Actor* a_actor);
	// As it was before Still. Whether it was still by us.
	bool PutBack(std::uint32_t a_ref);
	// Every one put back: before a save or a load, so no save holds one still. Those still held are made still again after.
	void PutBackAll();
	// Forgets them with nothing done to them: their world is gone.
	void Forget();
	[[nodiscard]] bool        IsStill(std::uint32_t a_ref);
	[[nodiscard]] std::size_t Count();

	// Whether the story manager starts a_quest at a place that a_location is, or is in: its quest node's own conditions name it,
	// as the place our player is in (GetInCurrentLocation) or the event's (GetEventData).
	[[nodiscard]] bool StartsAt(std::uint32_t a_quest, const RE::BGSLocation* a_location);
}
