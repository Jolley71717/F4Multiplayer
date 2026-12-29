#pragma once

#include "Protocol.h"

#include <cstddef>
#include <cstdint>
#include <string>

// The chests a settler's store sells from in our game, linked as its owner's game has them (StoreLevel.h). Main thread only.
//
// The links are in the world only: taken off before every save and put back after it, and taken off as the session ends or the
// copy goes (a link makes both its ends persistent).
namespace StoreLinks
{
	// Whether the workshop's scripts put a settler with a store's job in that faction.
	[[nodiscard]] bool IsStore(std::uint32_t a_faction);

	// How many level chests our own scripts linked the actor to: none for one we linked.
	[[nodiscard]] std::size_t OwnCount(RE::Actor* a_actor);

	// Another game's word of an NPC (its vendor list, or a spawn's factions): what its store sells from here on (Update).
	void Learn(const Protocol::NpcIdentity& a_identity);
	void Forget(std::uint32_t a_sessionId);

	// Links the loaded NPCs that are to be, and takes off what is no longer to be. Every frame; it looks every two seconds.
	void Update();

	void TakeOff(RE::Actor* a_actor);
	void BeforeSave();
	void OnGameLoaded();  // the world is another: what was linked in the last one is nothing here
	void Reset();         // the session ends

	[[nodiscard]] std::string Describe(RE::Actor* a_actor);
}
