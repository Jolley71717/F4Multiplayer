#pragma once

#include "Protocol.h"
#include "game/StandInGear.h"
#include "game/UsedIds.h"

#include <algorithm>
#include <chrono>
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
// off: the engine puts its outfit's items back on. The marked pieces are given before anything is taken (Order), so the copy
// never holds none of them in between. Which outfit's mark: MarkOutfit. What a dressing gave, and what the copy held of the
// owner's at a dressing, is its own from then on (Matched, Given): a pickpocket's take is never given back. It is never
// taken or given again, only taken off (kept in its pockets) where the owner's NPC now wears another, unless it has an
// outfit's mark (a gun matched at the first dressing kept the slot for good: the owner's next gun was never put on). A copy given up
// on loses what the engine rolled on top, all but its last marked item (Leftovers).
// The one gear an NPC spends is its throwables (a grenade, a mine, a molotov): a copy holds no more of one than its owner's
// NPC (Owner::counts, Plan::trim), and none once the owner's has thrown its last, its own or given ones included (Held::spent).
// By design that is any of a kind its lists can give, however the copy came by it: a grenade a player slipped into its
// pockets here goes too once the owner's NPC holds none (it can't be told from one of its roll, and the owner's NPC would
// have thrown it).
// What the owner's NPC came by in play and its lists can't give (a gunner's laser gun a raider picked up off a corpse, an
// item a script gave) is never given here (Unrolled says which): the rig's raider with a dead gunner's laser gun kept its
// own pipe gun in its hand in a friend's game. Given, a weapon an NPC picks up would be had twice (on the ground where it
// fell in the friend's game, and on the copy), and a player's dropped gun picked up by a raider once for each player.
// That covers only items outside the copy's own lists: one its lists can roll (a raider picking up another raider's pipe
// gun) can't be told from its roll, and is given like one.
// Pure, so it can be tested without the game: tests/RolledGearTests.cpp.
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
		bool outfit = false;     // a stack of it carries the mark of the copy's outfit (ExtraOutfitItem, MarkOutfit's)
		bool otherMark = false;  // a stack of it carries another outfit's mark (its sleep outfit's, an old outfit's)
		bool given = false;      // an earlier dressing gave it or matched it (Rollable's a_given): only ever taken off, or swapped for a marked one of itself
		std::uint32_t count = 1;  // how many of it, its stacks together
		// A throwable its own lists can give (Reach::Has: a grenade, a mine, a molotov), the gear an NPC spends: taken when its
		// owner's NPC has none, given or matched or not (a thrown molotov is gone), and held no more of than the owner's.
		bool spent = false;
	};

	// What our copy of a friend's NPC is to this game, for Dressable.
	struct Who
	{
		bool ourCompanion = false;     // it follows our player
		bool friendsCompanion = false;  // it follows a friend
		bool benchLinked = false;      // linked to a workbench here (a settler of ours, or the host's we have linked)
		bool settlerSpawn = false;     // a copy of the host's settler spawn (a beacon's recruit: Spawns places it unlinked)
		bool workshopNpc = false;      // in the workshop NPCs' faction (a plugin's settler at a settlement not linked here)
	};

	// Whether the copy is dressed to its owner's roll: not a companion's or a settler's, whose gear is what a player gave them
	// in that game, never a roll to put right. Any one of the signs is enough: a settler need not be linked here.
	[[nodiscard]] constexpr bool Dressable(const Who& a_who)
	{
		return !a_who.ourCompanion && !a_who.friendsCompanion && !a_who.benchLinked && !a_who.settlerSpawn && !a_who.workshopNpc;
	}

	// The outfits the engine knows an actor by: its NPC's default outfit (Actor::InitDefaultWornImpl reads it, and rolls it
	// again when the actor holds none of its items), the one its templates give it when its NPC has none of its own (an NPC
	// that takes its inventory from a template), and its sleep outfit.
	struct Outfits
	{
		std::uint32_t def = 0;
		std::uint32_t templated = 0;
		std::uint32_t sleep = 0;
	};

	// The outfit whose mark the copy's given armor carries: the outfit the engine marked its items with. Its own default (else
	// its templates'), unless the copy holds items marked with another outfit and none with that one: then the engine
	// marked them with that one (an outfit a script set, one this game resolved otherwise), and that is the one it looks
	// for. A sleep outfit's mark is never chosen: the engine dresses it only while the actor sleeps, and looks for the
	// default's when it wakes. a_seen: the outfit IDs the copy's stacks carry. 0: none (no outfit: nothing is rolled again).
	[[nodiscard]] inline std::uint32_t MarkOutfit(const Outfits& a_outfits, const std::vector<std::uint32_t>& a_seen)
	{
		const auto own = a_outfits.def != 0 ? a_outfits.def : a_outfits.templated;
		if (own != 0 && (a_seen.empty() || std::ranges::contains(a_seen, own))) {
			return own;
		}
		for (const auto seen : a_seen) {
			if (seen != 0 && seen != a_outfits.sleep) {
				return seen;
			}
		}
		return own;
	}

	// What the owner's copy wears and carries (Protocol::NpcEquipment with rolledRead).
	struct Owner
	{
		std::vector<std::uint32_t>       worn;
		std::vector<std::uint32_t>       carried;
		std::vector<Protocol::ItemMods>  mods;    // of worn items
		std::vector<Protocol::ItemCount> counts;  // of its throwables (Protocol::NpcEquipment::counts)
	};

	// Some of an item taken out (a copy holding more of a throwable than its owner's NPC).
	struct Trim
	{
		std::uint32_t item = 0;
		std::uint32_t count = 0;

		friend bool operator==(const Trim&, const Trim&) = default;
	};

	// One dressing, done in Order's order: give (marked first), take, unequip, equip.
	struct Plan
	{
		std::vector<std::uint32_t> take;     // every stack of it out (a quest's kept)
		std::vector<std::uint32_t> unequip;  // taken off, kept
		std::vector<std::uint32_t> give;     // one of it, built with the owner's mods (StandInGear::ModsOf of Owner::mods)
		std::vector<std::uint32_t> outfit;   // of give: given with the mark of the copy's outfit (the owner wears it)
		std::vector<std::uint32_t> equip;    // put on
		std::vector<Trim>          trim;     // some of a throwable taken out: the copy holds no more than the owner's NPC
		bool later = false;                  // a gun in its hand was only taken away: dress again REGIVE_GAP from now

		// Whether it changes what the copy carries (a match needs none of it).
		[[nodiscard]] bool Changes() const { return !take.empty() || !unequip.empty() || !give.empty() || !trim.empty(); }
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
			if (held.quest) {
				continue;  // a quest's
			}
			if (held.spent && !ownerHas(held.item)) {
				plan.take.push_back(held.item);  // a throwable the owner's NPC has none of: thrown there, so gone here too
				continue;
			}
			if (!ours(held.item)) {
				// Its own: nothing this game's roll gave it, or what a dressing gave it or found it holding (Held::given),
				// never taken or given. One of the latter is of the owner's roll, though, and worn where the owner's NPC
				// now wears another (it drew another gun, or put this one away) is only taken off, kept in its pockets,
				// so the owner's goes on in its place. Kept on, it filled the slot for good: the owner's new gun was
				// never given or put on (Johnny D. kept his pipe gun in a friend's game whatever the host's drew), and
				// the plan was empty, so the 2 s look and `gear` said it matched. Not one with an outfit's mark: the
				// engine puts its outfit's items back on.
				if (held.given && held.worn && !ownerWears(held.item) && !held.outfit && !held.otherMark && a_wearable(held.item) &&
					(a_slots(held.item) & unmatched) == 0) {
					plan.unequip.push_back(held.item);
				}
				continue;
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
				if (held.outfit || held.otherMark) {
					// An outfit's: taken off, the engine would put it on again. Swapped for one without the mark, carried.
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
		// No more of a throwable than the owner's NPC holds: what it threw there is gone here (never more given for a count:
		// a pickpocketed grenade would come back). Not of one swapped, whose new copy is the one it holds.
		for (const auto& held : a_copy) {
			if (!held.spent || held.quest || std::ranges::contains(plan.take, held.item)) {
				continue;
			}
			const auto theirs = std::ranges::find(a_owner.counts, held.item, &Protocol::ItemCount::item);
			if (theirs != a_owner.counts.end() && held.count > theirs->count) {
				plan.trim.push_back({ held.item, held.count - theirs->count });
			}
		}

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

	// One step of a dressing.
	struct Move
	{
		enum class Kind : std::uint8_t
		{
			kGive,
			kTake,
			kUnequip,
			kEquip,
		};
		Kind          kind = Kind::kGive;
		std::uint32_t item = 0;
		bool          marked = false;  // kGive: with the copy's outfit's mark (Plan::outfit)
		bool          spare = false;   // kTake: the stack this dressing just gave of it stays (the item is swapped)
		std::uint32_t count = 0;       // kTake: how many (Plan::trim); 0, every stack

		friend bool operator==(const Move&, const Move&) = default;
	};

	// A plan's steps in the order they are done: every give first, the marked ones first, then the takes, then off, then on.
	// Taken first, a copy losing its last marked items would hold none of its outfit's items until the gives: the engine
	// rolls its outfit again when it finds none (an unequip or a removal can reach Actor::InitDefaultWornImpl), so the gives
	// go first and a take of an item that is swapped spares the stack just given.
	[[nodiscard]] inline std::vector<Move> Order(const Plan& a_plan)
	{
		std::vector<Move> out;
		const auto        marked = [&](std::uint32_t a_item) { return std::ranges::contains(a_plan.outfit, a_item); };
		for (const bool first : { true, false }) {
			for (const auto item : a_plan.give) {
				if (marked(item) == first) {
					out.push_back({ Move::Kind::kGive, item, first, false });
				}
			}
		}
		for (const auto item : a_plan.take) {
			out.push_back({ Move::Kind::kTake, item, false, std::ranges::contains(a_plan.give, item) });
		}
		for (const auto& trim : a_plan.trim) {
			out.push_back({ Move::Kind::kTake, trim.item, false, false, trim.count });
		}
		for (const auto item : a_plan.unequip) {
			out.push_back({ Move::Kind::kUnequip, item });
		}
		for (const auto item : a_plan.equip) {
			out.push_back({ Move::Kind::kEquip, item });
		}
		return out;
	}

	// What the copy holds of the owner's after a dressing (what it kept: not taken, or taken and given again), sorted: its
	// own from then on, as what the dressing gave (Rollable's a_given). A living NPC's pockets are each player's own: a knife
	// of its own roll that matched the owner's, pickpocketed, is never given back on the next look or dressing.
	[[nodiscard]] inline std::vector<std::uint32_t> Matched(const Owner& a_owner, const std::vector<Held>& a_copy, const Plan& a_plan)
	{
		std::vector<std::uint32_t> out;
		for (const auto& held : a_copy) {
			const bool ownerHas = std::ranges::contains(a_owner.worn, held.item) || std::ranges::contains(a_owner.carried, held.item);
			if (ownerHas && (!std::ranges::contains(a_plan.take, held.item) || std::ranges::contains(a_plan.give, held.item))) {
				out.push_back(held.item);
			}
		}
		std::ranges::sort(out);
		out.erase(std::unique(out.begin(), out.end()), out.end());
		return out;
	}

	// When a copy is given up on (MAX_DRESSINGS: the engine undid each dressing), the last dressing it gets: only the takes of
	// what its owner has none of (the engine's last roll on top, which would be loot on its corpse that the owner's lacks),
	// nothing given or swapped. Never its last item marked as its outfit's: with none, the engine would roll the outfit
	// again; those few stay.
	[[nodiscard]] inline Plan Leftovers(const Plan& a_plan, const Owner& a_owner, const std::vector<Held>& a_copy)
	{
		Plan       out;
		const auto ownerHas = [&](std::uint32_t a_item) { return std::ranges::contains(a_owner.worn, a_item) || std::ranges::contains(a_owner.carried, a_item); };
		for (const auto item : a_plan.take) {
			if (!ownerHas(item) && !std::ranges::contains(a_plan.give, item)) {
				out.take.push_back(item);
			}
		}
		out.trim = a_plan.trim;  // more of a throwable than the owner's NPC holds: loot its corpse wouldn't have either
		const auto isMarked = [&](std::uint32_t a_item) {
			const auto it = std::ranges::find(a_copy, a_item, &Held::item);
			return it != a_copy.end() && it->outfit;
		};
		const bool hadMark = std::ranges::any_of(a_copy, [](const Held& a_held) { return a_held.outfit; });
		const bool keepsMark = std::ranges::any_of(a_copy, [&](const Held& a_held) { return a_held.outfit && !std::ranges::contains(out.take, a_held.item); });
		if (hadMark && !keepsMark) {
			std::erase_if(out.take, isMarked);
		}
		return out;
	}

	// The owner's items this copy's own lists can't give (a_reach: Reach::Has) and it doesn't hold, sorted: what the owner's
	// NPC came by in play (a gun picked up off a corpse, an item a script gave it), never given here (Make). Where it wears
	// one, the copy keeps its own in that slot. For `gear <ref>` and the rig's gearcmp.sh, which tell these apart from a
	// dressing that went wrong.
	template <class ReachHas>
	[[nodiscard]] std::vector<std::uint32_t> Unrolled(const Owner& a_owner, const std::vector<Held>& a_copy, ReachHas&& a_reach)
	{
		std::vector<std::uint32_t> out;
		for (const auto* list : { &a_owner.worn, &a_owner.carried }) {
			for (const auto item : *list) {
				if (!a_reach(item) && std::ranges::find(a_copy, item, &Held::item) == a_copy.end()) {
					out.push_back(item);
				}
			}
		}
		std::ranges::sort(out);
		out.erase(std::unique(out.begin(), out.end()), out.end());
		return out;
	}

	// What a copy wears that still differs from its owner's NPC with no rule to say why, when a dressing would change
	// nothing (Make's plan empty): `gear`'s match= says no for it, so the rig never reads a copy holding another gun as a
	// match. lacks: the owner's worn items it doesn't wear; extra: what it wears that the owner's doesn't.
	struct Unexplained
	{
		std::vector<std::uint32_t> lacks;
		std::vector<std::uint32_t> extra;

		[[nodiscard]] bool Empty() const { return lacks.empty() && extra.empty(); }
	};

	// Make's rules that leave a difference, each by design: what a_wearable says no to (a frame's pieces, armor in a frame,
	// what was made at runtime); an owner's item the copy doesn't hold and may not be given (Unrolled's, or one a dressing
	// gave and a player took since: a_rolled says no); a worn item of the copy's that its lists can't give (a_reached says
	// no: a unique, what this game gave it) or one with an outfit's mark that a dressing gave or matched (the engine puts it
	// back on), and the owner's worn item in the slots either fills; a worn item of the copy's in a slot where the owner's
	// wears what it can't have; a quest's item. a_rolled, a_wearable and a_slots as Make's; a_reached(item): Reach::Has.
	// Anything else is a dressing gone wrong: the 2 s look or `gear` said "match" for a copy whose gun was its owner's
	// first one, matched and kept for good (Make's given rule, before it put such a gun away).
	template <class Rolled, class Reached, class Wearable, class SlotsOf>
	[[nodiscard]] Unexplained Unexplain(const Owner& a_owner, const std::vector<Held>& a_copy, Rolled&& a_rolled, Reached&& a_reached, Wearable&& a_wearable, SlotsOf&& a_slots)
	{
		Unexplained out;
		const auto  ownerWears = [&](std::uint32_t a_item) { return std::ranges::contains(a_owner.worn, a_item); };
		const auto  heldOf = [&](std::uint32_t a_item) -> const Held* {
			const auto it = std::ranges::find(a_copy, a_item, &Held::item);
			return it != a_copy.end() ? &*it : nullptr;
		};
		Slots unmatched = 0;
		for (const auto item : a_owner.worn) {
			if (!heldOf(item) && !(a_rolled(item) && a_wearable(item))) {
				unmatched |= a_slots(item);
			}
		}
		Slots own = 0;  // filled by a worn item of the copy's that stays by design
		for (const auto& held : a_copy) {
			if (!held.worn || ownerWears(held.item) || !a_wearable(held.item)) {
				continue;
			}
			const bool kept = held.quest || !a_reached(held.item) || (held.given && (held.outfit || held.otherMark)) || (a_slots(held.item) & unmatched) != 0;
			if (kept) {
				own |= a_slots(held.item);
			} else {
				out.extra.push_back(held.item);
			}
		}
		for (const auto item : a_owner.worn) {
			const auto held = heldOf(item);
			if ((held && held->worn) || !a_wearable(item) || (!held && !a_rolled(item)) || (a_slots(item) & own) != 0) {
				continue;
			}
			out.lacks.push_back(item);
		}
		return out;
	}

	// The items a dressing put on each copy a moment ago, read as worn by the next dressing until LANDS has passed. An equip
	// the engine queues lands a moment after it is asked for (the console's equipitem always did): the rig's gunner copy
	// whose gun was swapped was dressed again 300 ms later (StandInGear::REGIVE_GAP), found the armor its first dressing had
	// put on not on yet, and put it on again, an equip sound each: three of the 41 equips in one 10 s window of a friend's
	// game (2026-11-29).
	class Landing
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr auto        LANDS = std::chrono::milliseconds{ 1500 };
		static constexpr std::size_t MAX_COPIES = 512;

		void Note(std::uint32_t a_ref, std::uint32_t a_item, Clock::time_point a_now)
		{
			if (rows.size() >= MAX_COPIES && !rows.contains(a_ref)) {
				Prune(a_now);
				if (rows.size() >= MAX_COPIES) {
					rows.clear();  // copies come and go: a note lost is one equip asked again
				}
			}
			auto& row = rows[a_ref];
			std::erase_if(row, [&](const auto& a_entry) { return a_entry.first == a_item || a_now - a_entry.second >= LANDS; });
			row.emplace_back(a_item, a_now);
		}

		// Whether a_item was put on a_ref less than LANDS before a_now.
		[[nodiscard]] bool Pending(std::uint32_t a_ref, std::uint32_t a_item, Clock::time_point a_now) const
		{
			const auto it = rows.find(a_ref);
			return it != rows.end() && std::ranges::any_of(it->second, [&](const auto& a_entry) { return a_entry.first == a_item && a_now - a_entry.second < LANDS; });
		}

		// a_copy (what a_ref holds) with what was put on it a moment ago read as worn.
		void Apply(std::uint32_t a_ref, std::vector<Held>& a_copy, Clock::time_point a_now) const
		{
			for (auto& held : a_copy) {
				held.worn = held.worn || Pending(a_ref, held.item, a_now);
			}
		}

		void Forget(std::uint32_t a_ref) { rows.erase(a_ref); }
		void Clear() { rows.clear(); }
		[[nodiscard]] std::size_t Size() const { return rows.size(); }

	private:
		void Prune(Clock::time_point a_now)
		{
			std::erase_if(rows, [&](auto& a_row) {
				std::erase_if(a_row.second, [&](const auto& a_entry) { return a_now - a_entry.second >= LANDS; });
				return a_row.second.empty();
			});
		}

		std::unordered_map<std::uint32_t, std::vector<std::pair<std::uint32_t, Clock::time_point>>> rows;
	};

	// What the dressings gave each copy and found it holding of its owner's (Matched), by the NPC's session ID, for our
	// reference it was given to: a copy placed again is another reference, with a fresh roll, dressed afresh,
	// even one the engine gave the last one's ID (UsedIds.h).
	class Given
	{
	public:
		// The items of a_id's copy a_ref; none for another reference.
		[[nodiscard]] std::vector<std::uint32_t> Of(std::uint32_t a_id, UsedIds::Reference a_ref) const
		{
			const auto it = rows.find(a_id);
			return it != rows.end() && it->second.ref == a_ref ? it->second.items : std::vector<std::uint32_t>{};
		}

		void Set(std::uint32_t a_id, UsedIds::Reference a_ref, std::vector<std::uint32_t> a_items)
		{
			if (a_items.empty()) {
				rows.erase(a_id);
				return;
			}
			rows[a_id] = { a_ref, std::move(a_items) };
		}

		// A report of its owner's came. One without its rolled gear (a_rolledRead false) says nothing of it: the owner's NPC
		// over the wire's bounds for a moment, an item with no ID here, or dead. Only a dead one's forgets what its copy was
		// given (a_dead: our copy is dead, or there is none), so the copy a cell's reset brings back to life, with a fresh roll
		// on the same reference, is dressed afresh; a living one keeps it, or its pickpocketed items would be given again.
		void Report(std::uint32_t a_id, bool a_rolledRead, bool a_dead)
		{
			if (!a_rolledRead && a_dead) {
				rows.erase(a_id);
			}
		}

		// Our copy died, or its spawn is over.
		void Died(std::uint32_t a_id) { rows.erase(a_id); }

		[[nodiscard]] bool Has(std::uint32_t a_id) const { return rows.contains(a_id); }

		void Clear() { rows.clear(); }

	private:
		struct Row
		{
			UsedIds::Reference         ref;
			std::vector<std::uint32_t> items;
		};
		std::unordered_map<std::uint32_t, Row> rows;
	};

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
