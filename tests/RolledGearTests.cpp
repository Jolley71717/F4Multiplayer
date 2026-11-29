#include "Test.h"
#include "game/RolledGear.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

// A friend's NPC's copy made to wear and carry what its owner's game rolled (src/game/RolledGear.h): the walk over the
// copy's own leveled sources, and the dressing that takes out what its roll gave otherwise and gives what it lacks.
// Seen on the rig: a raider spawned from a leveled base had a knife and no goggles in the host's game, a pool cue and
// goggles in the friend's.
namespace
{
	using RolledGear::Held;
	using RolledGear::Kind;
	using RolledGear::Node;
	using RolledGear::Owner;
	using RolledGear::Plan;
	using RolledGear::Root;
	using RolledGear::Slots;
	using List = std::vector<std::uint32_t>;

	// Forms of a made-up game.
	constexpr std::uint32_t LVL_RAIDER = 0x00047162;      // the NPC a raider is placed as (its template is the list)
	constexpr std::uint32_t LCHAR_RAIDER = 0x00100001;    // the raiders' leveled NPC list
	constexpr std::uint32_t RAIDER_A = 0x00100002;        // a raider template
	constexpr std::uint32_t RAIDER_B = 0x00100003;        // another
	constexpr std::uint32_t RAIDER_OUTFIT = 0x00100004;   // both templates' outfit
	constexpr std::uint32_t LL_RAIDER_ARMOR = 0x00100005;  // its leveled body armor
	constexpr std::uint32_t LL_RAIDER_EYES = 0x00100006;   // goggles or nothing
	constexpr std::uint32_t LL_RAIDER_WEAPON = 0x00100007;  // in the templates' inventory
	constexpr std::uint32_t RUNTIME_NPC = 0xFF000801;     // the roll our engine built (the copy's own base)
	constexpr std::uint32_t SETTLER = 0x00100008;         // an NPC with a fixed outfit
	constexpr std::uint32_t SETTLER_OUTFIT = 0x00100009;

	constexpr std::uint32_t LEATHERS = 0x00011001;       // body
	constexpr std::uint32_t HARNESS = 0x00011002;        // body
	constexpr std::uint32_t GOGGLES = 0x00011003;        // eyes
	constexpr std::uint32_t KNIFE = 0x00011004;          // hands
	constexpr std::uint32_t POOL_CUE = 0x00011005;       // hands
	constexpr std::uint32_t PIPE_GUN = 0x00011006;       // hands
	constexpr std::uint32_t MOLOTOV = 0x00011007;        // the grenade slot
	constexpr std::uint32_t SETTLER_CLOTHES = 0x00011008;  // body, fixed
	constexpr std::uint32_t COMBAT_SUIT = 0x00011009;    // body: no list here gives it (a player gave it, or another mod's)
	constexpr std::uint32_t T45_HELMET = 0x0001100A;     // a power armor piece, in a list
	constexpr std::uint32_t QUEST_NOTE = 0x0001100B;     // armor a quest holds (an alias's item)
	constexpr std::uint32_t MASK = 0x0001100C;           // head + eyes

	constexpr std::uint32_t BARREL_LONG = 0x00022001;
	constexpr std::uint32_t BARREL_SHORT = 0x00022002;

	const std::map<std::uint32_t, Node> GAME{
		{ LVL_RAIDER, { Kind::kNpc, { LCHAR_RAIDER } } },
		{ LCHAR_RAIDER, { Kind::kLeveled, { RAIDER_A, RAIDER_B } } },
		{ RAIDER_A, { Kind::kNpc, { RAIDER_OUTFIT, LL_RAIDER_WEAPON } } },
		{ RAIDER_B, { Kind::kNpc, { RAIDER_OUTFIT, LL_RAIDER_WEAPON, MOLOTOV } } },
		{ RUNTIME_NPC, { Kind::kNpc, { RAIDER_OUTFIT, LL_RAIDER_WEAPON } } },
		{ RAIDER_OUTFIT, { Kind::kOutfit, { LL_RAIDER_ARMOR, LL_RAIDER_EYES } } },
		{ LL_RAIDER_ARMOR, { Kind::kLeveled, { LEATHERS, HARNESS, T45_HELMET, MASK } } },
		{ LL_RAIDER_EYES, { Kind::kLeveled, { GOGGLES } } },
		{ LL_RAIDER_WEAPON, { Kind::kLeveled, { KNIFE, POOL_CUE, PIPE_GUN } } },
		{ SETTLER, { Kind::kNpc, { SETTLER_OUTFIT } } },
		{ SETTLER_OUTFIT, { Kind::kOutfit, { SETTLER_CLOTHES } } },
		{ LEATHERS, { Kind::kItem, {} } },
		{ HARNESS, { Kind::kItem, {} } },
		{ GOGGLES, { Kind::kItem, {} } },
		{ KNIFE, { Kind::kItem, {} } },
		{ POOL_CUE, { Kind::kItem, {} } },
		{ PIPE_GUN, { Kind::kItem, {} } },
		{ MOLOTOV, { Kind::kItem, {} } },
		{ SETTLER_CLOTHES, { Kind::kItem, {} } },
		{ COMBAT_SUIT, { Kind::kItem, {} } },
		{ T45_HELMET, { Kind::kItem, {} } },
		{ MASK, { Kind::kItem, {} } },
	};

	Node Look(std::uint32_t a_form)
	{
		const auto it = GAME.find(a_form);
		return it != GAME.end() ? it->second : Node{};
	}

	// A leveled raider's sources, as Equipment::WearRolled gathers them.
	RolledGear::Reach RaiderReach()
	{
		const std::vector<Root> roots{ { RUNTIME_NPC, true }, { LVL_RAIDER, false }, { RAIDER_A, true } };
		return RolledGear::Walk(roots, Look);
	}

	Slots SlotsOf(std::uint32_t a_item)
	{
		switch (a_item) {
		case LEATHERS:
		case HARNESS:
		case SETTLER_CLOTHES:
		case COMBAT_SUIT:
			return Slots{ 1 } << 3;
		case GOGGLES:
			return Slots{ 1 } << 17;
		case MASK:
			return (Slots{ 1 } << 0) | (Slots{ 1 } << 17);
		case T45_HELMET:
			return Slots{ 1 } << 0;
		case MOLOTOV:
			return Slots{ 1 } << 33;
		case QUEST_NOTE:
			return 0;
		default:
			return Slots{ 1 } << 32;  // a hand weapon
		}
	}

	bool InHand(std::uint32_t a_item)
	{
		return a_item == KNIFE || a_item == POOL_CUE || a_item == PIPE_GUN;
	}

	bool Wearable(std::uint32_t a_item)
	{
		return a_item != T45_HELMET && (a_item >> 24) != 0xFF;
	}

	bool Here(std::uint32_t)
	{
		return true;
	}

	// The copy has no outfit of its own (Plan::outfit stays empty), or has one: its armor may carry the outfit's mark.
	bool NoOutfit(std::uint32_t)
	{
		return false;
	}

	bool OutfitArmor(std::uint32_t a_item)
	{
		return !InHand(a_item) && a_item != MOLOTOV;
	}

	Plan Dress(const Owner& a_owner, const std::vector<Held>& a_copy, const RolledGear::Reach& a_reach = RaiderReach())
	{
		return RolledGear::Make(a_owner, a_copy, [&](std::uint32_t a_item) { return a_reach.Has(a_item); }, Wearable, SlotsOf, InHand, Here, NoOutfit);
	}

	// The same, for a copy with an outfit of its own.
	Plan DressOutfit(const Owner& a_owner, const std::vector<Held>& a_copy, const List& a_given = {})
	{
		const auto reach = RaiderReach();
		return RolledGear::Make(a_owner, a_copy, [&](std::uint32_t a_item) { return RolledGear::Rollable(reach, a_given, a_item); }, Wearable, SlotsOf, InHand, Here, OutfitArmor);
	}

	// An item the copy carries: worn or not, with its outfit's mark or not.
	Held Item(std::uint32_t a_item, bool a_worn, bool a_marked)
	{
		Held held{ a_item, a_worn };
		held.outfit = a_marked;
		return held;
	}

}

// --- the walk -----------------------------------------------------------------------------------------------------

TEST("rolled gear: a leveled raider's lists give every raider template's outfit pieces and weapons")
{
	const auto reach = RaiderReach();
	CHECK(!reach.cut);
	for (const auto item : { LEATHERS, HARNESS, GOGGLES, KNIFE, POOL_CUE, PIPE_GUN, MOLOTOV, T45_HELMET, MASK }) {
		CHECK(reach.Has(item));
	}
	CHECK(!reach.Has(COMBAT_SUIT));
	CHECK(!reach.Has(SETTLER_CLOTHES));
}

TEST("rolled gear: a fixed outfit's piece is no roll: nothing reached outside a leveled list counts")
{
	const std::vector<Root> roots{ { SETTLER, false } };
	const auto              reach = RolledGear::Walk(roots, Look);
	CHECK(reach.items.empty());
	// A leveled actor's own base is its roll: what its outfit's lists give counts, and so does a fixed piece under it.
	const std::vector<Root> leveled{ { SETTLER, true } };
	CHECK(RolledGear::Walk(leveled, Look).Has(SETTLER_CLOTHES));
}

TEST("rolled gear: a walk stops at its bound and says so; a list that names itself ends")
{
	const std::map<std::uint32_t, Node> loop{
		{ 1, { Kind::kLeveled, { 2, 1 } } },
		{ 2, { Kind::kLeveled, { 1, 3 } } },
		{ 3, { Kind::kItem, {} } },
	};
	const auto look = [&](std::uint32_t a_form) {
		const auto it = loop.find(a_form);
		return it != loop.end() ? it->second : Node{};
	};
	const std::vector<Root> roots{ { 1, false } };
	const auto              whole = RolledGear::Walk(roots, look);
	CHECK(!whole.cut);
	CHECK((whole.items == List{ 3 }));
	const auto cut = RolledGear::Walk(roots, look, 1);
	CHECK(cut.cut);
	CHECK(cut.items.empty());
}

TEST("rolled gear: a list of more than 255 entries is walked to its end")
{
	std::map<std::uint32_t, Node> game{ { 1, { Kind::kLeveled, {} } } };
	for (std::uint32_t i = 0; i < 300; ++i) {
		game[1].next.push_back(0x00200000 + i);
		game[0x00200000 + i] = { Kind::kItem, {} };
	}
	const std::vector<Root> roots{ { 1, false } };
	const auto              reach = RolledGear::Walk(roots, [&](std::uint32_t a_form) { return game.at(a_form); });
	CHECK(reach.items.size() == 300u);
	CHECK(reach.Has(0x00200000 + 299));
}

// --- the dressing ---------------------------------------------------------------------------------------------------

TEST("rolled gear: the rig's raider: the pool cue and goggles of our roll go, the owner's knife is given and put on")
{
	const Owner             owner{ .worn = { LEATHERS, KNIFE } };
	const std::vector<Held> copy{ { LEATHERS, true }, { POOL_CUE, true }, { GOGGLES, true } };
	const auto              plan = Dress(owner, copy);
	CHECK((plan.take == List{ POOL_CUE, GOGGLES }));
	CHECK((plan.give == List{ KNIFE }));
	CHECK((plan.equip == List{ KNIFE }));
	CHECK(plan.unequip.empty());
	CHECK(!plan.later);
	CHECK(plan.Changes());
}

TEST("rolled gear: what a dressing gave the copy is its own: a pickpocketed knife is not given again, nor one not landed yet")
{
	const auto  reach = RaiderReach();
	List        given;
	const auto  rollable = [&](std::uint32_t a_item) { return RolledGear::Rollable(reach, given, a_item); };
	const auto  dress = [&](const Owner& a_owner, const std::vector<Held>& a_copy) { return RolledGear::Make(a_owner, a_copy, rollable, Wearable, SlotsOf, InHand, Here, NoOutfit); };
	const Owner owner{ .worn = { LEATHERS, KNIFE } };
	// The rig's raider: the knife is given (Equipment::WearRolled notes it).
	const auto first = dress(owner, { { LEATHERS, true }, { POOL_CUE, true } });
	CHECK((first.give == List{ KNIFE }));
	given = first.give;
	// The friend pickpockets it (the take stays in their game), and the copy is dressed again (loaded again, its owner's next
	// report): no second knife, and nothing more of its own is taken for the slot its knife left.
	const auto again = dress(owner, { { LEATHERS, true } });
	CHECK(again.Empty());
	// The console's additem hasn't landed yet when a second dressing comes: the knife isn't given twice either.
	CHECK(dress(owner, { { LEATHERS, true } }).give.empty());
	// What it was given and still has is put on if it took it off, but never taken or swapped.
	const auto worn = dress(Owner{ .worn = { LEATHERS }, .carried = { GOGGLES } }, { { LEATHERS, true }, { KNIFE, true } });
	CHECK(worn.take.empty());
	CHECK((worn.give == List{ GOGGLES }));
	const auto onAgain = dress(owner, { { LEATHERS, true }, { KNIFE, false } });
	CHECK((onAgain.equip == List{ KNIFE }));
	CHECK(!onAgain.Changes());
	// A copy of another reference (placed again, a fresh roll) starts with nothing given: the knife is given to it.
	CHECK((Dress(owner, { { LEATHERS, true } }).give == List{ KNIFE }));
}

TEST("rolled gear: the other raider: same weapon, other clothes: its body piece swapped, the weapon left alone")
{
	const Owner             owner{ .worn = { HARNESS, PIPE_GUN } };
	const std::vector<Held> copy{ { LEATHERS, true }, { PIPE_GUN, true, false, std::vector<Protocol::ItemMod>{} } };
	const auto              plan = Dress(owner, copy);
	CHECK((plan.take == List{ LEATHERS }));
	CHECK((plan.give == List{ HARNESS }));
	CHECK((plan.equip == List{ HARNESS }));
}

TEST("rolled gear: a copy that matches its owner's needs nothing, and dressing it again changes nothing")
{
	const Owner             owner{ .worn = { LEATHERS, KNIFE }, .carried = { MOLOTOV } };
	const std::vector<Held> copy{ { LEATHERS, true }, { KNIFE, true }, { MOLOTOV, false } };
	const auto              plan = Dress(owner, copy);
	CHECK(plan.Empty());
	CHECK(!plan.Changes());
}

TEST("rolled gear: what the owner carries and doesn't wear is given unworn, and ours worn is only taken off")
{
	const Owner             owner{ .worn = { LEATHERS }, .carried = { GOGGLES, PIPE_GUN } };
	const std::vector<Held> copy{ { LEATHERS, true }, { GOGGLES, true } };
	const auto              plan = Dress(owner, copy);
	CHECK(plan.take.empty());
	CHECK((plan.unequip == List{ GOGGLES }));
	CHECK((plan.give == List{ PIPE_GUN }));
	CHECK(plan.equip.empty());
}

TEST("rolled gear: nothing the copy's lists can't give is given or taken: a settler the host dressed, a player's gift")
{
	// The owner wears armor no list here gives (a player gave it there): our copy keeps its own body piece, and is given nothing.
	const Owner             owner{ .worn = { COMBAT_SUIT, KNIFE } };
	const std::vector<Held> copy{ { LEATHERS, true }, { KNIFE, true } };
	const auto              plan = Dress(owner, copy);
	CHECK(plan.Empty());
	// Our copy wears what no list gives (our player gave it, or our story): it is never taken, and its slot stays its own.
	const Owner             theirs{ .worn = { HARNESS, KNIFE } };
	const std::vector<Held> ours{ { COMBAT_SUIT, true }, { KNIFE, true } };
	const auto              kept = Dress(theirs, ours);
	CHECK(kept.take.empty());
	CHECK(kept.give.empty());
	CHECK(kept.equip.empty());
}

TEST("rolled gear: an unmatched slot keeps ours, but the rest is matched")
{
	// The owner wears a combat suit (no list here gives it) and a knife; ours a rolled body piece and a pool cue.
	const Owner             owner{ .worn = { COMBAT_SUIT, KNIFE } };
	const std::vector<Held> copy{ { LEATHERS, true }, { POOL_CUE, true }, { GOGGLES, true } };
	const auto              plan = Dress(owner, copy);
	CHECK((plan.take == List{ POOL_CUE, GOGGLES }));
	CHECK((plan.give == List{ KNIFE }));
	CHECK((plan.equip == List{ KNIFE }));
}

TEST("rolled gear: power armor pieces are never given, put on or taken; a quest's item is never taken")
{
	const Owner             owner{ .worn = { T45_HELMET, LEATHERS } };
	const std::vector<Held> copy{ { LEATHERS, true }, { QUEST_NOTE, true, true } };
	const auto              plan = Dress(owner, copy);
	CHECK(plan.Empty());
	// One of ours, rolled but a power armor piece, stays too.
	const Owner             bare{ .worn = { LEATHERS } };
	const std::vector<Held> ours{ { LEATHERS, true }, { T45_HELMET, false } };
	CHECK(Dress(bare, ours).Empty());
}

TEST("rolled gear: a worn piece of theirs whose slot a kept piece of ours fills is not given to lie in the inventory")
{
	// Ours wears a mask (head and eyes) no list here gives; the owner wears goggles: none given, the mask stays.
	const RolledGear::Reach noMask{ { LEATHERS, GOGGLES, KNIFE } };
	const Owner             owner{ .worn = { LEATHERS, GOGGLES } };
	const std::vector<Held> copy{ { LEATHERS, true }, { MASK, true } };
	const auto              plan = Dress(owner, copy, noMask);
	CHECK(plan.Empty());
}

TEST("rolled gear: a gun in the hand with other mods is taken away now and given later; one carried is swapped at once")
{
	const Protocol::ItemMods longBarrel{ PIPE_GUN, 3, { { BARREL_LONG, 1, 0 } } };
	const Owner              owner{ .worn = { LEATHERS, PIPE_GUN }, .mods = { longBarrel } };
	const std::vector<Held>  copy{ { LEATHERS, true }, { PIPE_GUN, true, false, std::vector<Protocol::ItemMod>{ { BARREL_SHORT, 1, 0 } } } };
	const auto               plan = Dress(owner, copy);
	CHECK((plan.take == List{ PIPE_GUN }));
	CHECK(plan.give.empty());
	CHECK(plan.equip.empty());
	CHECK(plan.later);
	// The next dressing finds none: given, built with theirs, and put on.
	const std::vector<Held> after{ { LEATHERS, true } };
	const auto              next = Dress(owner, after);
	CHECK((next.give == List{ PIPE_GUN }));
	CHECK((next.equip == List{ PIPE_GUN }));
	CHECK(!next.later);
	// Not in its hand (carried): swapped there and then.
	const std::vector<Held> carried{ { LEATHERS, true }, { PIPE_GUN, false, false, std::vector<Protocol::ItemMod>{ { BARREL_SHORT, 1, 0 } } } };
	const auto              swap = Dress(owner, carried);
	CHECK((swap.take == List{ PIPE_GUN }));
	CHECK((swap.give == List{ PIPE_GUN }));
	CHECK((swap.equip == List{ PIPE_GUN }));
	CHECK(!swap.later);
	// The same mods: kept.
	const std::vector<Held> same{ { LEATHERS, true }, { PIPE_GUN, true, false, std::vector<Protocol::ItemMod>{ { BARREL_LONG, 1, 0 } } } };
	CHECK(Dress(owner, same).Empty());
}

TEST("rolled gear: a grenade of our roll the owner lacks goes; theirs is given")
{
	const Owner             owner{ .worn = { LEATHERS, KNIFE, MOLOTOV } };
	const std::vector<Held> copy{ { LEATHERS, true }, { KNIFE, true } };
	const auto              plan = Dress(owner, copy);
	CHECK((plan.give == List{ MOLOTOV }));
	CHECK((plan.equip == List{ MOLOTOV }));
}

// --- the outfit's mark ----------------------------------------------------------------------------------------------
// The engine rolls an actor's outfit again whenever it holds none of the items marked as its outfit's
// (Actor::InitDefaultWornImpl asks TESObjectREFR::HasOutfitItems, and the AI runs it again and again). On the rig the
// dressing took every piece of each raider copy's own outfit roll and gave the owner's unmarked: a few seconds later each
// copy had a new hood, leg piece or underwear on as well.

TEST("rolled gear: the rig's raider: the owner's worn armor goes in marked as the copy's outfit's, its weapon not")
{
	const Owner             owner{ .worn = { HARNESS, KNIFE } };
	const std::vector<Held> copy{ Item(LEATHERS, true, true), Item(GOGGLES, true, true), Item(POOL_CUE, true, false) };
	const auto              plan = DressOutfit(owner, copy);
	CHECK((plan.take == List{ LEATHERS, GOGGLES, POOL_CUE }));  // every marked piece of its own roll
	CHECK((plan.give == List{ HARNESS, KNIFE }));
	CHECK((plan.outfit == List{ HARNESS }));  // so it still holds one of its outfit's items
	CHECK((plan.equip == List{ HARNESS, KNIFE }));
	// What the rig ran: nothing marked, and the copy left with none of its outfit's items.
	CHECK(Dress(owner, copy).outfit.empty());
}

TEST("rolled gear: a dressing never takes the last marked item without one: an unmarked piece of the owner's is swapped")
{
	// Ours wears the owner's body piece unmarked (from another list of its roll) and marked goggles the owner lacks.
	const Owner             owner{ .worn = { LEATHERS, KNIFE } };
	const std::vector<Held> copy{ Item(LEATHERS, true, false), Item(GOGGLES, true, true), Item(KNIFE, true, false) };
	const auto              plan = DressOutfit(owner, copy);
	CHECK((plan.take == List{ GOGGLES, LEATHERS }));
	CHECK((plan.give == List{ LEATHERS }));
	CHECK((plan.outfit == List{ LEATHERS }));
	CHECK((plan.equip == List{ LEATHERS }));
	// A copy that had none marked (an NPC whose armor comes from its inventory's lists) is left so: nothing swapped.
	const std::vector<Held> unmarked{ Item(LEATHERS, true, false), Item(GOGGLES, true, false), Item(KNIFE, true, false) };
	const auto              left = DressOutfit(owner, unmarked);
	CHECK((left.take == List{ GOGGLES }));
	CHECK(left.give.empty());
	CHECK(left.outfit.empty());
	// One still marked after the takes: nothing swapped either.
	const std::vector<Held> stillMarked{ Item(LEATHERS, true, true), Item(GOGGLES, true, true), Item(KNIFE, true, false) };
	const auto              kept = DressOutfit(owner, stillMarked);
	CHECK((kept.take == List{ GOGGLES }));
	CHECK(kept.give.empty());
}

TEST("rolled gear: a marked piece the owner only carries is swapped for an unmarked one, not taken off")
{
	// Taken off, the engine would put its outfit's piece on again.
	const Owner             owner{ .worn = { LEATHERS }, .carried = { GOGGLES } };
	const std::vector<Held> copy{ Item(LEATHERS, true, true), Item(GOGGLES, true, true) };
	const auto              plan = DressOutfit(owner, copy);
	CHECK((plan.take == List{ GOGGLES }));
	CHECK((plan.give == List{ GOGGLES }));
	CHECK(plan.outfit.empty());
	CHECK(plan.unequip.empty());
	CHECK(plan.equip.empty());
	// Unmarked, it is only taken off, as before.
	const std::vector<Held> unmarked{ Item(LEATHERS, true, true), Item(GOGGLES, true, false) };
	const auto              off = DressOutfit(owner, unmarked);
	CHECK((off.unequip == List{ GOGGLES }));
	CHECK(off.take.empty());
}

TEST("rolled gear: a dressed copy looked at again matches; one the engine rolled again is put right and keeps a mark")
{
	const Owner owner{ .worn = { HARNESS, KNIFE } };
	const List  given{ HARNESS, KNIFE };
	// After the dressing: the owner's harness marked, its knife: a second look (NpcSync's CheckRolled) finds nothing to do.
	CHECK(DressOutfit(owner, { Item(HARNESS, true, true), Item(KNIFE, true, false) }, given).Empty());
	// What the rig's copies had a few seconds after a dressing that gave the harness unmarked: the engine's new roll of the
	// outfit, goggles on and leathers carried (the body slot was the harness's). Its new pieces go, and the harness it was
	// given is swapped for a marked one, or the engine would roll the outfit again.
	const std::vector<Held> rolledAgain{ Item(HARNESS, true, false), Item(KNIFE, true, false), Item(GOGGLES, true, true), Item(LEATHERS, false, true) };
	std::vector<Held>       withGiven = rolledAgain;
	withGiven[0].given = true;
	withGiven[1].given = true;
	const auto plan = DressOutfit(owner, withGiven, given);
	CHECK((plan.take == List{ GOGGLES, LEATHERS, HARNESS }));
	CHECK((plan.give == List{ HARNESS }));
	CHECK((plan.outfit == List{ HARNESS }));
	CHECK((plan.equip == List{ HARNESS }));
	// The knife it was given is never taken or given again.
	CHECK(!std::ranges::contains(plan.take, KNIFE));
}

TEST("rolled gear: a copy the engine keeps undoing is given up on until its owner's report changes")
{
	RolledGear::Book book;
	constexpr std::uint32_t ID = 0xFF000123;
	for (int i = 0; i < RolledGear::MAX_DRESSINGS - 1; ++i) {
		CHECK(book.May(ID));
		CHECK(!book.Dressed(ID, true));
	}
	CHECK(book.May(ID));
	CHECK(book.Dressed(ID, true));  // the last
	CHECK(!book.May(ID));
	CHECK(book.GaveUp() == 1u);
	book.Renew(ID);
	CHECK(book.May(ID));
	// A match between resets the count.
	for (int i = 0; i < RolledGear::MAX_DRESSINGS - 1; ++i) {
		book.Dressed(ID, true);
	}
	book.Dressed(ID, false);
	CHECK(!book.Dressed(ID, true));
	CHECK(book.May(ID));
}
