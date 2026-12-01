#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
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
//
// A pickup is judged on a later sweep (the engine may finish it a frame or two late) and asked again while the drop still
// lies there: only after TRIES asks is it counted failed and left. Each body keeps its own drops' state, keyed by the drop's
// handle, and forgets it when its watch ends: the pickup frees the drop's form ID, the engine hands it out again (quite likely
// to the next body's drop), and a set of IDs kept across bodies skipped that drop. While our player has the body's loot menu
// open nothing is put back (the menu lists the drop as an entry of its own, on the reference lying there): the watch runs on
// until WATCH after the menu closes. A body turned to ash (ExtraAshPileRef: the actor disabled, with no 3D) keeps its drop on
// the ground: the item-work gate never opens for an actor with no 3D, and an item added to one is the case that gate was made
// for (the engine's queued item work crashed a joining game), so it is left untried rather than risked; said once a body.
namespace DeathDropRules
{
	using Clock = std::chrono::steady_clock;

	constexpr auto          WATCH = std::chrono::seconds(8);         // how long after a death its drops are looked for
	constexpr auto          SWEEP = std::chrono::milliseconds(250);  // how often a watched body is looked at
	constexpr float         REACH = 2000.0f;                         // a dropped item farther than this from the body is left
	constexpr std::size_t   MAX_WATCHED = 256;                       // bodies watched at once (a mass death keeps the newest)
	constexpr std::size_t   MAX_LISTED = 64;                         // entries of one body's dropped-item list read at most
	constexpr std::int32_t  MAX_COUNT = 10000;                       // a stack's count read past this is taken as 1
	constexpr std::uint8_t  TRIES = 3;                               // pickups asked of one drop, each judged on the next sweep
	constexpr std::uint8_t  TOLD_HELD = 1;                           // Book::First: the body was looted while watched
	constexpr std::uint8_t  TOLD_ASH = 2;                            // Book::First: the body turned to ash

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

	// What to do with one drop of a watched body at a sweep (Book::Look).
	enum class Step
	{
		kNothing,  // nothing: settled already, taken by a player first, or being picked up (judged on the next sweep)
		kTry,      // ask the engine's pickup now (Book::Asked after asking)
		kLanded,   // the pickup asked on an earlier sweep took it off the ground: count it put back
		kFailed,   // still lying after TRIES asks: count it failed, and leave it
	};

	// The bodies being watched. A death's two events (the fall's start, then its end) each add it: the watch runs WATCH from
	// the last one, and from the last sweep that found our player looting it (Hold). Due hands out each body at most once
	// every SWEEP and forgets those whose watch is over.
	// Each body keeps its own drops' state, keyed by the drop's handle (an ObjectRefHandle's value: its slot and that slot's
	// age, so a reference freed by the pickup whose form ID the engine hands out again, quite likely to the next body's drop,
	// is a new key), and forgets it with the body: one body's drop never stands for another's.
	class Book
	{
	public:
		void Add(std::uint32_t a_id, Clock::time_point a_now)
		{
			if (a_id == 0) {
				return;
			}
			if (const auto it = watched.find(a_id); it != watched.end()) {
				it->second.until = (std::max)(it->second.until, a_now + WATCH);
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
				End(oldest->second);
				watched.erase(oldest);
			}
			watched.emplace(a_id, Entry{ a_now + WATCH, a_now });
		}

		// Our player has the body's loot menu open: nothing is put back now (the menu lists the drop as an entry of its own, on
		// the reference lying there), and the watch runs on until WATCH after the last sweep that found the menu open.
		void Hold(std::uint32_t a_id, Clock::time_point a_now)
		{
			if (const auto it = watched.find(a_id); it != watched.end()) {
				it->second.until = (std::max)(it->second.until, a_now + WATCH);
			}
		}

		std::vector<std::uint32_t> Due(Clock::time_point a_now)
		{
			std::vector<std::uint32_t> due;
			for (auto it = watched.begin(); it != watched.end();) {
				if (a_now > it->second.until) {
					End(it->second);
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

		// One drop of a watched body, seen at a sweep: a_lying, it lies loose for the rules to put back (Judge: kBack); not, it
		// is off the ground or gone (kGone). A drop the rules leave (kLeave) is never looked at.
		Step Look(std::uint32_t a_id, std::uint32_t a_key, bool a_lying)
		{
			const auto it = watched.find(a_id);
			if (it == watched.end() || a_key == 0) {
				return Step::kNothing;
			}
			auto& drops = it->second.drops;
			const auto d = drops.find(a_key);
			if (d == drops.end()) {
				if (!a_lying || drops.size() >= MAX_LISTED) {
					return Step::kNothing;  // never asked for: a player took it first, or it went
				}
				drops.emplace(a_key, Drop{});
				return Step::kTry;
			}
			auto& drop = d->second;
			if (drop.settled) {
				return Step::kNothing;
			}
			if (!a_lying) {
				drop.settled = drop.tries > 0;
				return drop.tries > 0 ? Step::kLanded : Step::kNothing;
			}
			if (drop.tries >= TRIES) {
				drop.settled = true;
				return Step::kFailed;
			}
			return Step::kTry;
		}

		// The pickup of a_key was asked for just now (after Look said kTry and the actor was ready).
		void Asked(std::uint32_t a_id, std::uint32_t a_key)
		{
			if (const auto it = watched.find(a_id); it != watched.end()) {
				if (const auto d = it->second.drops.find(a_key); d != it->second.drops.end()) {
					++d->second.tries;
				}
			}
		}

		// True the first time it is asked for this watch of a_id with a_what (a TOLD_ bit): a word said once per body.
		bool First(std::uint32_t a_id, std::uint8_t a_what)
		{
			const auto it = watched.find(a_id);
			if (it == watched.end() || (it->second.told & a_what) != 0) {
				return false;
			}
			it->second.told = static_cast<std::uint8_t>(it->second.told | a_what);
			return true;
		}

		// Drops whose pickup was asked and never seen land before their body's watch ended (counted failed), since last asked.
		std::uint32_t TakeUnsettled()
		{
			return std::exchange(unsettled, 0);
		}

		[[nodiscard]] bool        Watches(std::uint32_t a_id) const { return watched.contains(a_id); }
		[[nodiscard]] std::size_t Size() const { return watched.size(); }
		void                      Clear()
		{
			watched.clear();
			unsettled = 0;
		}

	private:
		struct Drop
		{
			std::uint8_t tries = 0;
			bool         settled = false;
		};

		struct Entry
		{
			Clock::time_point                          until;
			Clock::time_point                          next;
			std::uint8_t                               told = 0;  // TOLD_ bits
			std::unordered_map<std::uint32_t, Drop> drops;
		};

		void End(const Entry& a_entry)
		{
			for (const auto& [key, drop] : a_entry.drops) {
				if (drop.tries > 0 && !drop.settled) {
					++unsettled;
				}
			}
		}

		std::unordered_map<std::uint32_t, Entry> watched;
		std::uint32_t                            unsettled = 0;
	};
}
