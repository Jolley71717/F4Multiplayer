#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

// What the engine puts out of an NPC's body into the world on its own goes back into the body, in every game of a session
// (src/game/DeathDrops.cpp; GitHub #720). Kept free of the game so it can be tested.
//
// As an NPC dies the engine drops the weapon in its hands to the ground: a new reference (0xFF......, made at runtime, so no
// other game has it), recorded in the dying actor's dropped-item list (ExtraDroppedItemList, with the weapon's ExtraItemDropper
// naming the actor back), which is why the corpse's loot menu lists it too. Each game's copy drops what that copy holds in its
// hands at that moment, if anything: the runner's copy fights, a friend's copy is dressed from its own inventory (GearPlan never
// unequips), and a copy killed by a friend's report may hold nothing drawn. On the rig (2026-11-30, 0.26.1's main) a Diamond City
// guard the host's game ran and killed dropped its pipe gun there while the VM's copy dropped its baton; another dropped in one
// game only; and a copy killed in a game that doesn't run it (the console's kill: the session drops that death and the copy is
// raised) left its weapon lying in that game beside an NPC alive in both. A ground weapon is no game's but the one it fell in,
// so each player could take what lay in their own world and what the other game's body still held.
//
// So the drop is undone where it happens, in every game: each NPC that dies is watched for WATCH, and whatever its dropped-item
// list names that still lies loose in the world (and that the engine made for the drop) is picked up into the body again by the
// engine's own pickup (Actor::PickUpObject: the item keeps its mods). Every game's body then holds its whole roll, which the
// session rolls the same everywhere (docs/SHARED-ROLLS.md), and what players take from it goes by the loot rules as for any
// body (weapons and armor are each player's own: docs/DESIGN.md, "Shared world"). Anything else the list names that the NPC
// dropped while it lived (only in the game that ran it then) and that still lies there untaken is brought back as it dies too.
// A quest's item (held in an alias), one that is not in the world any more (a player took it, or it went), one a plugin placed
// and one that lies far off are left as they are.
namespace DeathDropRules
{
	using Clock = std::chrono::steady_clock;

	constexpr auto          WATCH = std::chrono::seconds(8);         // how long after a death its drops are looked for
	constexpr auto          SWEEP = std::chrono::milliseconds(250);  // how often a watched body is looked at
	constexpr float         REACH = 2000.0f;                         // a dropped item farther than this from the body is left
	constexpr std::size_t   MAX_WATCHED = 256;                       // bodies watched at once (a mass death keeps the newest)
	constexpr std::size_t   MAX_LISTED = 64;                         // entries of one body's dropped-item list read at most
	constexpr std::int32_t  MAX_COUNT = 10000;                       // a stack's count read past this is taken as 1

	// One entry of a body's dropped-item list, as the game reads it.
	struct Item
	{
		bool  there = false;           // the handle names a reference
		bool  madeAtRuntime = false;   // its form ID is 0xFF......: the engine made it (a drop), never a plugin's placed item
		bool  inWorld = false;         // in a cell (not picked up into an inventory)
		bool  deleted = false;
		bool  disabled = false;
		bool  questItem = false;       // a quest holds it in an alias
		bool  carriable = false;       // its base is a thing an inventory holds
		float distance = 0.0f;         // from the body
	};

	enum class Verdict
	{
		kBack,   // put back into the body
		kGone,   // nothing to do: not there, picked up already, deleted or switched off
		kLeave,  // left where it lies: a quest's item, one the engine didn't make, not an item, or far off
	};

	constexpr Verdict Judge(const Item& a_item)
	{
		if (!a_item.there || !a_item.inWorld || a_item.deleted || a_item.disabled) {
			return Verdict::kGone;
		}
		if (!a_item.madeAtRuntime || a_item.questItem || !a_item.carriable || !(a_item.distance <= REACH)) {
			return Verdict::kLeave;
		}
		return Verdict::kBack;
	}

	// The count a dropped reference's stack holds (ExtraCount's), as the pickup takes it: none read, or one past reason, is 1.
	constexpr std::int32_t CountOf(std::int32_t a_read)
	{
		return a_read >= 1 && a_read <= MAX_COUNT ? a_read : 1;
	}

	// The bodies being watched. A death's two events (the fall's start, then its end) each add it: the watch runs WATCH from
	// the last one. Due hands out each body at most once every SWEEP and forgets those whose watch is over.
	class Book
	{
	public:
		void Add(std::uint32_t a_id, Clock::time_point a_now)
		{
			if (a_id == 0) {
				return;
			}
			if (const auto it = watched.find(a_id); it != watched.end()) {
				it->second.until = a_now + WATCH;
				return;
			}
			if (watched.size() >= MAX_WATCHED) {
				// the one whose watch ends first makes room
				auto oldest = watched.begin();
				for (auto it = watched.begin(); it != watched.end(); ++it) {
					if (it->second.until < oldest->second.until) {
						oldest = it;
					}
				}
				watched.erase(oldest);
			}
			watched.emplace(a_id, Entry{ a_now + WATCH, a_now });
		}

		std::vector<std::uint32_t> Due(Clock::time_point a_now)
		{
			std::vector<std::uint32_t> due;
			for (auto it = watched.begin(); it != watched.end();) {
				if (a_now > it->second.until) {
					it = watched.erase(it);
					continue;
				}
				if (a_now >= it->second.next) {
					it->second.next = a_now + SWEEP;
					due.push_back(it->first);
				}
				++it;
			}
			return due;
		}

		[[nodiscard]] bool        Watches(std::uint32_t a_id) const { return watched.contains(a_id); }
		[[nodiscard]] std::size_t Size() const { return watched.size(); }
		void                      Clear() { watched.clear(); }

	private:
		struct Entry
		{
			Clock::time_point until;
			Clock::time_point next;
		};

		std::unordered_map<std::uint32_t, Entry> watched;
	};
}
