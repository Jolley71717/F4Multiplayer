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
// A pickup is judged on a later sweep (the engine may finish it a frame or two late) by what the body holds, not by its
// dropped-item list (the engine may take the entry out as it picks the item up): more of the drop's base than before the first
// ask is put back, and is never asked again (a late pickup must not add a second one). Still lying and not in the body, it is
// asked again: only after TRIES asks is it counted failed and left. A put-back adds the drop to the body and nothing else:
// the engine's pickup of a gun also hands over rounds for it that the body never held (on the rig, 2026-12-01: a guard's
// pipe gun put back in the VM's game brought 24 .38 rounds, its body 36 to the host's 12; GitHub #731), so whatever the body
// holds more of when the drop lands than before the first ask, past the drop itself, is taken back out of it (Surplus):
// ammo or any other item, the drop's own base beyond its count too. Each game's body then holds what it held as it died. Each body keeps its own drops' state, keyed by the drop's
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

	// A body's inventory as (base, count): any order, a base in several stacks counted in each.
	struct Count
	{
		std::uint32_t item = 0;
		std::int64_t  count = 0;
		bool          operator==(const Count&) const = default;
	};
	using Inventory = std::vector<Count>;

	constexpr std::int64_t Total(const Inventory& a_inventory, std::uint32_t a_item)
	{
		std::int64_t n = 0;
		for (const auto& c : a_inventory) {
			if (c.item == a_item) {
				n += c.count;
			}
		}
		return n;
	}

	// What a put-back brought into the body that it never held: every base a_after holds more of than a_before, less the drop
	// itself (a_count of a_base). Never a base it holds no more of, never more than it gained; in a_after's order.
	inline Inventory Surplus(const Inventory& a_before, const Inventory& a_after, std::uint32_t a_base, std::int64_t a_count)
	{
		Inventory surplus;
		for (const auto& c : a_after) {
			if (c.item == 0 || std::ranges::any_of(surplus, [&](const Count& a_s) { return a_s.item == c.item; })) {
				continue;
			}
			auto more = Total(a_after, c.item) - Total(a_before, c.item);
			if (c.item == a_base) {
				more -= (std::max)(a_count, std::int64_t{ 0 });
			}
			if (more > 0) {
				surplus.push_back({ c.item, more });
			}
		}
		return surplus;
	}

	// What to do with one drop of a watched body at a sweep (Book::Look for a drop never asked for, Book::Settle for one asked).
	enum class Step
	{
		kNothing,  // nothing: settled already, or taken by a player first (gone, and not into the body)
		kTry,      // ask the engine's pickup now (Book::Asked after asking)
		kLanded,   // the body holds more of the drop's base than before the first ask: count it put back, never ask again
		kFailed,   // still lying, not in the body, after TRIES asks: count it failed, and leave it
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

		// A drop of a watched body found in its dropped-item list: a_lying, it lies loose for the rules to put back (Judge:
		// kBack); not, it is off the ground or gone (kGone). A drop the rules leave (kLeave) is never looked at. Only a drop
		// never asked for is judged here: one asked for is judged by Settle, whether the list still names it or not (the
		// engine may take the entry out as it picks the item up).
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
			return !d->second.settled && d->second.tries == 0 && a_lying ? Step::kTry : Step::kNothing;
		}

		// The pickup of a_key was asked for just now (after Look or Settle said kTry and the actor was ready). a_base and
		// a_count: the drop's base form and its stack's count; a_held: the body's inventory just before the ask. The first
		// ask's is the one the drop is judged against: a pickup the engine finishes late must not be asked again once the body
		// holds more, and what it brought past the drop is measured from there (Surplus).
		void Asked(std::uint32_t a_id, std::uint32_t a_key, std::uint32_t a_base, std::int64_t a_count, Inventory a_held)
		{
			if (const auto it = watched.find(a_id); it != watched.end()) {
				if (const auto d = it->second.drops.find(a_key); d != it->second.drops.end()) {
					if (d->second.tries == 0) {
						d->second.base = a_base;
						d->second.count = a_count;
						d->second.held = std::move(a_held);
					}
					++d->second.tries;
				}
			}
		}

		// The drops of a_id asked for and not settled yet: each judged at every sweep by Settle.
		struct Pending
		{
			std::uint32_t key = 0;
			std::uint32_t base = 0;
			bool          operator==(const Pending&) const = default;
		};
		[[nodiscard]] std::vector<Pending> Asking(std::uint32_t a_id) const
		{
			std::vector<Pending> out;
			if (const auto it = watched.find(a_id); it != watched.end()) {
				for (const auto& [key, drop] : it->second.drops) {
					if (drop.tries > 0 && !drop.settled) {
						out.push_back({ key, drop.base });
					}
				}
			}
			return out;
		}

		// A drop asked for, judged by what the body holds (a_now: its inventory now), not by the dropped-item list: more of
		// the drop's base than before the first ask, it landed (even if the reference still lies there: never asked again, so
		// a late pickup can't put a second one in), and what the pickup brought past the drop is owed back (Owed); not in the
		// body and gone from the ground, a player took it first; still lying, asked again, until TRIES asks.
		Step Settle(std::uint32_t a_id, std::uint32_t a_key, bool a_lying, const Inventory& a_now)
		{
			const auto it = watched.find(a_id);
			if (it == watched.end()) {
				return Step::kNothing;
			}
			const auto d = it->second.drops.find(a_key);
			if (d == it->second.drops.end() || d->second.settled || d->second.tries == 0) {
				return Step::kNothing;
			}
			auto& drop = d->second;
			if (Total(a_now, drop.base) > Total(drop.held, drop.base)) {
				drop.settled = true;
				auto& owed = it->second.owed;
				for (const auto& extra : Surplus(drop.held, a_now, drop.base, drop.count)) {
					const auto o = std::ranges::find(owed, extra.item, &Count::item);
					if (o != owed.end()) {
						o->count = (std::max)(o->count, extra.count);  // two drops' landings seen at once: one surplus, not two
					} else {
						owed.push_back(extra);
					}
				}
				drop.held = {};
				return Step::kLanded;
			}
			if (!a_lying) {
				drop.settled = true;
				return Step::kNothing;
			}
			if (drop.tries >= TRIES) {
				drop.settled = true;
				return Step::kFailed;
			}
			return Step::kTry;
		}

		// What a_id's put-backs brought into it past their drops (Settle), to be taken back out: nothing more is asked of it
		// until it is (GaveBack), so the next drop's first ask measures from a body that holds only what it held. Empty when
		// nothing is owed.
		[[nodiscard]] Inventory Owed(std::uint32_t a_id) const
		{
			const auto it = watched.find(a_id);
			return it != watched.end() ? it->second.owed : Inventory{};
		}

		// What Owed said was taken out of a_id.
		void GaveBack(std::uint32_t a_id)
		{
			if (const auto it = watched.find(a_id); it != watched.end()) {
				it->second.owed.clear();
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

		// Drops whose pickup was asked and never seen land before their body's watch ended, and bodies whose owed surplus was
		// never taken back out (each counted failed), since last asked.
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
			std::uint8_t  tries = 0;
			bool          settled = false;
			std::uint32_t base = 0;   // its base form (the first ask's)
			std::int64_t  count = 0;  // its stack's count (the first ask's)
			Inventory     held;       // the body's inventory just before the first ask (let go once it lands)
		};

		struct Entry
		{
			Clock::time_point                          until;
			Clock::time_point                          next;
			std::uint8_t                               told = 0;  // TOLD_ bits
			std::unordered_map<std::uint32_t, Drop> drops;
			Inventory                                owed;  // brought in past the drops, to be taken back out (Owed)
		};

		void End(const Entry& a_entry)
		{
			if (!a_entry.owed.empty()) {
				++unsettled;
			}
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
