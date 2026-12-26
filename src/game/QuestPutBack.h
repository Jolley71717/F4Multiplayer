#pragma once

#include <chrono>
#include <cstdint>
#include <unordered_map>

// An NPC a quest stage put somewhere and restrained there, found in another cell while the quest still needs it: moved
// there once more, as the stage did. For saves in which a friend's late copy pulled it away (QuestNpcHold says how), which
// nothing in the game mends: the stage is done and is never run again, and a restrained NPC walks nowhere. Which stages do
// this is read from the game's scripts (QuestPlacements.h). Kept free of the game so it can be tested.
namespace QuestPutBack
{
	using Clock = std::chrono::steady_clock;

	// How long it has been out of place before it is moved: the stage's own script, or a friend's game that takes the NPC
	// on, comes first.
	inline constexpr auto SETTLE = std::chrono::seconds(10);

	struct Facts
	{
		bool          running = false;    // the quest runs and is not completed
		bool          placed = false;     // the stage that put the NPC there is done here
		bool          goneOn = false;     // a later stage that moves or frees the NPC is done, or waits to be set
		bool          usable = false;     // the NPC is found, alive, switched on and not deleted
		bool          companion = false;  // ... and follows our player
		bool          run = false;        // a game runs it, ours or a friend's
		bool          talking = false;    // a player is in a conversation with it, or it holds ours in one
		bool          inScene = false;
		bool          fighting = false;
		bool          seen = false;  // its 3D is loaded here, or a player stands in its cell
		std::uint32_t cell = 0;      // the interior it is in (0: outdoors, or not known)
		bool          whereKnown = false;
		std::uint32_t markerCell = 0;  // the interior the stage put it in
	};

	enum class Why : std::uint8_t
	{
		kMisplaced,  // to be moved
		kNotNow,     // the quest has not come to it, or has gone on
		kUnusable,   // dead, off or missing
		kInPlace,
		kBusy,  // run by a game, talking, in a scene, fighting, someone's companion
		kSeen,
	};

	inline Why Judge(const Facts& a_facts)
	{
		if (!a_facts.running || !a_facts.placed || a_facts.goneOn) {
			return Why::kNotNow;
		}
		if (!a_facts.usable || !a_facts.whereKnown || a_facts.markerCell == 0) {
			return Why::kUnusable;
		}
		if (a_facts.cell == a_facts.markerCell) {
			return Why::kInPlace;
		}
		if (a_facts.run || a_facts.companion || a_facts.talking || a_facts.inScene || a_facts.fighting) {
			return Why::kBusy;
		}
		return a_facts.seen ? Why::kSeen : Why::kMisplaced;
	}

	// Since when each NPC has been out of place without a break, and those moved since the last load.
	class Book
	{
	public:
		// True when the NPC is to be moved now. Never twice for one NPC until Loaded.
		bool Look(std::uint32_t a_npc, Why a_why, Clock::time_point a_now)
		{
			auto& entry = npcs[a_npc];
			if (entry.moved) {
				return false;
			}
			if (a_why != Why::kMisplaced) {
				entry.waiting = false;
				return false;
			}
			if (!entry.waiting) {
				entry.waiting = true;
				entry.since = a_now;
			}
			if (a_now - entry.since < SETTLE) {
				return false;
			}
			entry.moved = true;
			return true;
		}

		// A save was loaded, or a new game begun: the NPCs are other ones.
		void Loaded() { npcs.clear(); }

	private:
		struct Entry
		{
			Clock::time_point since{};
			bool              waiting = false;
			bool              moved = false;
		};

		std::unordered_map<std::uint32_t, Entry> npcs;
	};
}
