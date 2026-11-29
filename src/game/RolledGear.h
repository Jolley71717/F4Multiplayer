#pragma once

#include "Protocol.h"
#include "game/StandInGear.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// What a friend's NPC (mirrored here) is given and has taken so it wears and carries the gear its owner's game rolled.
//
// Each game rolls an NPC's gear on its own: its outfit's leveled lists (a raider's leathers, goggles or none), the
// leveled lists in its inventory (its weapon: a knife in one game, a pool cue in the other), and the object template of
// each weapon (a pipe gun's barrel and grip). The NPC's template (its body, name and legendary roll) is the session's
// (docs/SHARED-ROLLS.md), but its gear was not: the host's raider had a knife and no goggles, the friend's copy a pool
// cue and goggles. GearPlan only ever equipped what the copy carried, so a copy whose roll lacked the owner's item wore
// its own.
//
// Now the owner's report says everything the NPC carries (Protocol::NpcEquipment::rolledRead: its worn items, the armor
// and weapons it carries besides, and the mods on what it wears), and a copy is made to match it, but only in what its
// own game rolled: an item is touched only when the copy's own leveled sources can give it (Walk: the NPC's outfits, its
// inventory's lists, and its leveled templates', reached through a leveled list). So:
// - its rolled items its owner's copy has none of are taken out (the pool cue, the goggles);
// - the owner's items it lacks are given, built with the owner's mods, when its own lists could give them (the knife);
// - a worn weapon or armor piece whose copy here carries other mods than the owner's is swapped for one built with
//   theirs (a gun in its hand only taken away in this dressing and given in the next: StandInGear::REGIVE_GAP);
// - what it wears that the owner's copy only carries is taken off.
// What its lists can't give is never given (a unique, a power armor piece, a settler's armor the host handed over), and
// what they can't give is never taken (what this game's story or player gave it). Where the owner wears something that
// can't be had here, the copy keeps its own in that slot.
// The outfit's items carry its mark (ExtraOutfitItem, the outfit's ID on the stack), and the engine rolls the outfit
// afresh whenever the actor holds none of them: Actor::InitDefaultWornImpl (1.11.240 +CA8BE0), which the AI runs again
// and again (AIProcess::CheckforNewPackage_High and others) and the NPC's parts as its 3D is built, asks
// TESObjectREFR::HasOutfitItems and, when there is none, adds every entry of the outfit again (AddOutfitFunctor, rolled
// at the actor's level), then puts the outfit's items on. The rig's raiders lost every piece of their outfit's roll to a
// dressing (their own leathers, underwear and hood taken, the owner's given unmarked) and had a new hood, leg piece and
// underwear on them a few seconds later. So the owner's worn armor a copy is given carries the copy's outfit's mark
// (Plan::outfit), and a dressing never leaves a copy that had marked items without one (it swaps one of the owner's it
// holds unmarked for a marked one). A marked piece the owner only carries is swapped for an unmarked one rather than taken
// off: the engine puts its outfit's items back on. Pure, so it can be tested without the game: tests/RolledGearTests.cpp.
namespace RolledGear
{
	using Slots = std::uint64_t;

	// The forms a walk looks at, at most: a raider's lists are a few hundred.
	constexpr std::size_t MAX_NODES = 4096;
	// Dressings in a row that changed something with no match between them: past it the copy keeps what it has, as
	// before (the engine undoing ours each time, say), until its owner's report changes.
	constexpr int MAX_DRESSINGS = 6;

	// What a form is to the walk.
	enum class Kind : std::uint8_t
	{
		kOther,    // nothing gear comes from (ammo, a misc item, a missing form)
		kItem,     // an armor piece or a weapon: a leaf
		kNpc,      // an NPC: its outfits, its inventory and its templates follow
		kOutfit,   // an outfit: its items follow
		kLeveled,  // a leveled list (items or NPCs): its entries follow, rolled
	};

	struct Node
	{
		Kind                       kind = Kind::kOther;
		std::vector<std::uint32_t> next;
	};

	// Where a walk starts: the NPC the copy is (its own base), and for a leveled one the NPC it was placed as and the
	// roll's templates. leveled: what is reached from it was rolled already (a leveled actor's own base is its roll).
	struct Root
	{
		std::uint32_t form = 0;
		bool          leveled = false;
	};

	// The items a copy's own leveled sources can give, sorted.
	struct Reach
	{
		std::vector<std::uint32_t> items;
		bool                       cut = false;  // the walk stopped at MAX_NODES

		[[nodiscard]] bool Has(std::uint32_t a_item) const { return std::ranges::binary_search(items, a_item); }
	};

	// The items reachable from a_roots through at least one leveled list (or from a leveled root): what this game's roll
	// could have given the copy. a_look(form) -> Node. Each form is looked at at most twice (once not yet under a leveled
	// list, once under one), and a_max forms at most.
	template <class Look>
	Reach Walk(std::span<const Root> a_roots, Look&& a_look, std::size_t a_max = MAX_NODES)
	{
		Reach                                   out;
		std::unordered_set<std::uint64_t>       seen;
		std::unordered_map<std::uint32_t, Node> nodes;
		std::deque<Root>                        queue(a_roots.begin(), a_roots.end());
		std::size_t                             looked = 0;
		while (!queue.empty()) {
			const auto at = queue.front();
			queue.pop_front();
			if (at.form == 0 || !seen.insert((std::uint64_t{ at.form } << 1) | (at.leveled ? 1u : 0u)).second) {
				continue;
			}
			auto found = nodes.find(at.form);
			if (found == nodes.end()) {
				if (looked >= a_max) {
					out.cut = true;
					break;
				}
				++looked;
				found = nodes.emplace(at.form, a_look(at.form)).first;
			}
			const auto& node = found->second;
			switch (node.kind) {
			case Kind::kItem:
				if (at.leveled) {
					out.items.push_back(at.form);
				}
				break;
			case Kind::kNpc:
			case Kind::kOutfit:
				for (const auto next : node.next) {
					queue.push_back({ next, at.leveled });
				}
				break;
			case Kind::kLeveled:
				for (const auto next : node.next) {
					queue.push_back({ next, true });
				}
				break;
			case Kind::kOther:
				break;
			}
		}
		std::ranges::sort(out.items);
		out.items.erase(std::unique(out.items.begin(), out.items.end()), out.items.end());
		return out;
	}

	// Whether a dressing may give, take or swap a_item on a copy (Make's a_rolled): its own leveled sources can give it, and
	// no earlier dressing of this copy gave it one (a_given). What a dressing gave is the copy's own from then on: a living
	// NPC's pockets are each player's own (a pickpocket's take is never the session's), so a knife given, pickpocketed and
	// given again on the copy's next dressing (loaded again, its owner's next report) would be a knife for every visit. An
	// item the console's additem gave, which lands a moment later, isn't given a second time meanwhile either.
	[[nodiscard]] inline bool Rollable(const Reach& a_reach, const std::vector<std::uint32_t>& a_given, std::uint32_t a_item)
	{
		return a_reach.Has(a_item) && !std::ranges::contains(a_given, a_item);
	}

	// One armor piece or weapon the copy carries (its stacks together).
	struct Held
	{
		std::uint32_t item = 0;
		bool          worn = false;   // a stack of it is flagged equipped
		bool          quest = false;  // a stack of it is a quest's: never taken
		// The mods on its worn copy (else its first), nullopt for a copy without an instance extra (StandInGear::ChooseCopy).
		std::optional<std::vector<Protocol::ItemMod>> mods;
		bool outfit = false;  // a stack of it carries the mark of the copy's own outfit (ExtraOutfitItem)
		bool given = false;   // an earlier dressing gave it (Rollable's a_given): only ever swapped for a marked one of itself
	};

	// What the owner's copy wears and carries (Protocol::NpcEquipment with rolledRead).
	struct Owner
	{
		std::vector<std::uint32_t>      worn;
		std::vector<std::uint32_t>      carried;
		std::vector<Protocol::ItemMods> mods;  // of worn items
	};

	// One dressing, done in this order: take, unequip, give, equip.
	struct Plan
	{
		std::vector<std::uint32_t> take;     // every stack of it out (a quest's kept)
		std::vector<std::uint32_t> unequip;  // taken off, kept
		std::vector<std::uint32_t> give;     // one of it, built with the owner's mods (StandInGear::ModsOf of Owner::mods)
		std::vector<std::uint32_t> outfit;   // of give: given with the mark of the copy's outfit (the owner wears it)
		std::vector<std::uint32_t> equip;    // put on
		bool later = false;                  // a gun in its hand was only taken away: dress again REGIVE_GAP from now

		// Whether it changes what the copy carries (a match needs none of it).
		[[nodiscard]] bool Changes() const { return !take.empty() || !unequip.empty() || !give.empty(); }
		[[nodiscard]] bool Empty() const { return !Changes() && equip.empty() && !later; }
	};

	// The dressing that makes a_copy wear and carry what a_owner's copy does, as far as this game rolled it.
	// a_rolled(item): the copy's own leveled sources can give it (Reach::Has). a_wearable(item): an armor piece or weapon of
	// this game, not a power armor piece or frame item, not made at runtime: what may be given or put on. a_slots(item): see
	// GearPlan::Slots. a_inHand(item): a weapon held in the hand (not a grenade or mine). a_resolves(mod): this game has the
	// mod (StandInGear::Buildable). a_outfitPiece(item): an armor piece, and the copy has an outfit of its own: what may carry
	// its outfit's mark (Plan::outfit).
	template <class Rolled, class Wearable, class SlotsOf, class InHand, class Resolves, class OutfitPiece>
	Plan Make(const Owner& a_owner, const std::vector<Held>& a_copy, Rolled&& a_rolled, Wearable&& a_wearable, SlotsOf&& a_slots, InHand&& a_inHand, Resolves&& a_resolves,
		OutfitPiece&& a_outfitPiece)
	{
		Plan       plan;
		const auto ownerWears = [&](std::uint32_t a_item) { return std::ranges::contains(a_owner.worn, a_item); };
		const auto ownerHas = [&](std::uint32_t a_item) { return ownerWears(a_item) || std::ranges::contains(a_owner.carried, a_item); };
		const auto heldOf = [&](std::uint32_t a_item) -> const Held* {
			const auto it = std::ranges::find(a_copy, a_item, &Held::item);
			return it != a_copy.end() ? &*it : nullptr;
		};
		const auto ours = [&](std::uint32_t a_item) { return a_rolled(a_item) && a_wearable(a_item); };

		// The slots the owner's copy fills with something the copy can't come to wear (it has none, and its lists can't
		// give one): the copy keeps its own there.
		Slots unmatched = 0;
		for (const auto item : a_owner.worn) {
			if (!heldOf(item) && !ours(item)) {
				unmatched |= a_slots(item);
			}
		}

		std::vector<std::uint32_t> regiven;  // taken to be given again with the owner's mods, in this dressing
		std::vector<std::uint32_t> awaited;  // taken, its new copy given in a later dressing
		for (const auto& held : a_copy) {
			if (held.quest || !ours(held.item)) {
				continue;  // its own: a quest's, or nothing this game's roll gave it
			}
			if (!ownerHas(held.item)) {
				if (held.worn && (a_slots(held.item) & unmatched) != 0) {
					continue;  // nothing of theirs to wear there in its place
				}
				plan.take.push_back(held.item);
				continue;
			}
			if (ownerWears(held.item)) {
				const auto theirs = StandInGear::ModsOf(a_owner.mods, held.item);
				const auto buildable = StandInGear::Buildable(theirs, a_resolves);
				if (StandInGear::ChooseCopy(buildable ? &*buildable : nullptr, held.mods, StandInGear::IsPlain(theirs)) == StandInGear::Copy::kReplace) {
					plan.take.push_back(held.item);
					if (StandInGear::TakeAwayFirst(StandInGear::Copy::kReplace, held.worn, a_inHand(held.item))) {
						awaited.push_back(held.item);
						plan.later = true;
					} else {
						regiven.push_back(held.item);
						plan.give.push_back(held.item);
						if (a_outfitPiece(held.item)) {
							plan.outfit.push_back(held.item);
						}
					}
				}
			} else if (held.worn && (a_slots(held.item) & unmatched) == 0) {
				if (held.outfit) {
					// Its outfit's: taken off, the engine would put it on again. Swapped for one without the mark, carried.
					plan.take.push_back(held.item);
					plan.give.push_back(held.item);
				} else {
					plan.unequip.push_back(held.item);
				}
			}
		}

		// What it wears and keeps that the owner's copy doesn't wear: its slots stay its own (GearPlan's rule), and nothing of
		// the owner's for them is given (it would only lie in its inventory: a second weapon on its corpse).
		Slots kept = 0;
		for (const auto& held : a_copy) {
			if (held.worn && !ownerWears(held.item) && !std::ranges::contains(plan.take, held.item) && !std::ranges::contains(plan.unequip, held.item)) {
				kept |= a_slots(held.item);
			}
		}

		// The owner's items it lacks, worn ones first: those carry the copy's outfit's mark (armor), the carried ones don't.
		const auto give = [&](std::uint32_t a_item, bool a_worn) {
			if (!heldOf(a_item) && ours(a_item) && !std::ranges::contains(plan.give, a_item)) {
				plan.give.push_back(a_item);
				if (a_worn && a_outfitPiece(a_item)) {
					plan.outfit.push_back(a_item);
				}
			}
		};
		for (const auto item : a_owner.worn) {
			if ((a_slots(item) & kept) == 0) {
				give(item, true);
			}
		}
		for (const auto item : a_owner.carried) {
			give(item, false);
		}

		// Never the last of its outfit's marked items taken with none given: the engine would roll its outfit again. One of
		// the owner's worn pieces it holds unmarked (of its roll, or one an earlier dressing gave it unmarked) is swapped for a
		// marked one. A copy that had none marked is left so.
		const auto marked = [&](bool a_after) {
			std::size_t count = 0;
			for (const auto& held : a_copy) {
				count += held.outfit && (!a_after || !std::ranges::contains(plan.take, held.item)) ? 1 : 0;
			}
			return count + (a_after ? plan.outfit.size() : 0);
		};
		if (marked(false) != 0 && marked(true) == 0) {
			for (const auto item : a_owner.worn) {
				const auto held = heldOf(item);
				if (held && !held->quest && (ours(item) || (held->given && a_wearable(item))) && a_outfitPiece(item) && !std::ranges::contains(plan.take, item) &&
					(a_slots(item) & kept) == 0) {
					plan.take.push_back(item);
					plan.give.push_back(item);
					plan.outfit.push_back(item);
					regiven.push_back(item);
					break;
				}
			}
		}

		for (const auto item : a_owner.worn) {
			const auto held = heldOf(item);
			const bool given = std::ranges::contains(plan.give, item);
			const bool regive = std::ranges::contains(regiven, item);
			if (std::ranges::contains(awaited, item) || std::ranges::contains(plan.equip, item) || !a_wearable(item)) {
				continue;
			}
			if (!given && (!held || std::ranges::contains(plan.take, item))) {
				continue;  // it won't carry one
			}
			if (held && held->worn && !regive) {
				continue;  // on already
			}
			if ((a_slots(item) & kept) != 0) {
				continue;
			}
			plan.equip.push_back(item);
		}
		return plan;
	}

	// The copies' dressings in a row that changed something: one the engine keeps undoing is given up on (MAX_DRESSINGS)
	// until its owner's report changes.
	class Book
	{
	public:
		// Whether a_id may be dressed to its owner's roll now.
		[[nodiscard]] bool May(std::uint32_t a_id) const
		{
			const auto it = rows.find(a_id);
			return it == rows.end() || it->second < MAX_DRESSINGS;
		}

		// A dressing was done: a_changed, it took, gave or took off something. True when that was the last it gets.
		bool Dressed(std::uint32_t a_id, bool a_changed)
		{
			if (!a_changed) {
				rows.erase(a_id);
				return false;
			}
			auto& row = rows[a_id];
			++row;
			if (row == MAX_DRESSINGS) {
				++gaveUp;
				return true;
			}
			return false;
		}

		// Its owner's report changed (or it went): dressed afresh.
		void Renew(std::uint32_t a_id) { rows.erase(a_id); }

		void Clear() { rows.clear(); }

		[[nodiscard]] std::uint32_t GaveUp() const { return gaveUp; }

	private:
		std::unordered_map<std::uint32_t, int> rows;
		std::uint32_t                          gaveUp = 0;
	};
}
