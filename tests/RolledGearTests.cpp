#include "Test.h"
#include "game/GearPlan.h"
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

	// Our copy, by its ID and its handle.
	constexpr UsedIds::Reference AsRef(std::uint32_t a_ref, std::uint32_t a_handle = 0x00100007) { return UsedIds::Of(a_ref, a_handle); }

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

TEST("rolled gear: a copy in a power armor frame gets its owner's gun; its armor waits until it is out of the frame")
{
	// Equipment::PlanRolled's rule in a frame: only what goes in its hands (GearPlan::InHands). An Atom Cat in power armor
	// had a rifle in one game and its own roll's shotgun in another: a copy in a frame used to be left alone.
	const auto reach = RaiderReach();
	const auto inFrame = [](std::uint32_t a_item) { return Wearable(a_item) && GearPlan::InHands(SlotsOf(a_item)); };
	const Owner owner{ .worn = { T45_HELMET, KNIFE }, .carried = { LEATHERS } };
	const std::vector<Held> copy{ { T45_HELMET, true }, { POOL_CUE, true }, { HARNESS, false } };
	const auto plan = RolledGear::Make(owner, copy, [&](std::uint32_t a_item) { return reach.Has(a_item); }, inFrame, SlotsOf, InHand, Here, NoOutfit);
	CHECK((plan.take == List{ POOL_CUE }));
	CHECK((plan.give == List{ KNIFE }));
	CHECK((plan.equip == List{ KNIFE }));
	CHECK(plan.unequip.empty());

	// Out of its frame, the 2 s look (RolledCheck) plans its armor too: its harness for the owner's leathers.
	const std::vector<Held> out{ { KNIFE, true, false, std::vector<Protocol::ItemMod>{} }, { HARNESS, false } };
	const auto later = Dress(owner, out);
	CHECK((later.take == List{ HARNESS }));
	CHECK((later.give == List{ LEATHERS }));
	CHECK(later.equip.empty());
	// And in the frame the same copy matches: nothing to do.
	CHECK(RolledGear::Make(owner, out, [&](std::uint32_t a_item) { return reach.Has(a_item); }, inFrame, SlotsOf, InHand, Here, NoOutfit).Empty());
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

// --- the review's round: the order, the matched items, the given book, giving up, settlers, which outfit ------------
namespace
{
	using RolledGear::Move;

	// A copy's stacks as a dressing's moves change them: a give adds a stack (marked or not, new), a take removes every
	// stack of the item but the new one it spares.
	struct Stack
	{
		std::uint32_t item = 0;
		bool          marked = false;
		bool          fresh = false;
	};

	std::size_t MarkedIn(const std::vector<Stack>& a_stacks)
	{
		return static_cast<std::size_t>(std::ranges::count_if(a_stacks, [](const Stack& a_stack) { return a_stack.marked; }));
	}

	// Applies the moves; the fewest marked stacks the copy held after any move.
	std::size_t FewestMarked(std::vector<Stack>& a_stacks, const std::vector<Move>& a_moves)
	{
		std::size_t fewest = MarkedIn(a_stacks);
		for (const auto& move : a_moves) {
			if (move.kind == Move::Kind::kGive) {
				a_stacks.push_back({ move.item, move.marked, true });
			} else if (move.kind == Move::Kind::kTake) {
				std::erase_if(a_stacks, [&](const Stack& a_stack) { return a_stack.item == move.item && !(move.spare && a_stack.fresh); });
			}
			fewest = std::min(fewest, MarkedIn(a_stacks));
		}
		return fewest;
	}
}

TEST("rolled gear: the marked pieces are given before anything is taken, so the copy always holds one of its outfit's")
{
	// The rig's raider, its plan written out: its own marked leathers and goggles go, the owner's harness goes in marked.
	// The gives are listed unmarked first, to see the marked one put first.
	Plan plan;
	plan.take = { LEATHERS, GOGGLES, POOL_CUE };
	plan.give = { KNIFE, HARNESS };
	plan.outfit = { HARNESS };
	plan.equip = { HARNESS, KNIFE };
	const auto moves = RolledGear::Order(plan);
	const std::vector<Move> expected{
		{ Move::Kind::kGive, HARNESS, true, false },
		{ Move::Kind::kGive, KNIFE, false, false },
		{ Move::Kind::kTake, LEATHERS, false, false },
		{ Move::Kind::kTake, GOGGLES, false, false },
		{ Move::Kind::kTake, POOL_CUE, false, false },
		{ Move::Kind::kEquip, HARNESS, false, false },
		{ Move::Kind::kEquip, KNIFE, false, false },
	};
	CHECK(moves == expected);
	std::vector<Stack> copy{ { LEATHERS, true }, { GOGGLES, true }, { POOL_CUE, false } };
	CHECK(FewestMarked(copy, moves) == 1);
	CHECK(copy.size() == 2);  // the harness (marked) and the knife

	// Taken first, as the first round did, the copy held none of its outfit's items between the takes and the gives.
	std::vector<Stack>      before{ { LEATHERS, true }, { GOGGLES, true }, { POOL_CUE, false } };
	const std::vector<Move> takesFirst{
		{ Move::Kind::kTake, LEATHERS },
		{ Move::Kind::kTake, GOGGLES },
		{ Move::Kind::kTake, POOL_CUE },
		{ Move::Kind::kGive, HARNESS, true },
		{ Move::Kind::kGive, KNIFE },
	};
	CHECK(FewestMarked(before, takesFirst) == 0);
}

TEST("rolled gear: a swapped item's take spares the stack just given")
{
	// Its leathers unmarked swapped for marked ones (the last marked item, its goggles, goes).
	Plan plan;
	plan.take = { GOGGLES, LEATHERS };
	plan.give = { LEATHERS };
	plan.outfit = { LEATHERS };
	plan.equip = { LEATHERS };
	const auto              moves = RolledGear::Order(plan);
	const std::vector<Move> expected{
		{ Move::Kind::kGive, LEATHERS, true, false },
		{ Move::Kind::kTake, GOGGLES, false, false },
		{ Move::Kind::kTake, LEATHERS, false, true },
		{ Move::Kind::kEquip, LEATHERS, false, false },
	};
	CHECK(moves == expected);
	std::vector<Stack> copy{ { LEATHERS, false }, { GOGGLES, true }, { KNIFE, false } };
	CHECK(FewestMarked(copy, moves) == 1);
	CHECK(copy.size() == 2);
	CHECK(copy[0].item == KNIFE);
	CHECK(copy[1].item == LEATHERS);
	CHECK(copy[1].marked);
}

TEST("rolled gear: what the copy held of the owner's at a dressing is its own: a pickpocketed knife is not given back")
{
	// Its own roll matched the owner's: leathers and a knife. Nothing to do.
	const Owner             owner{ .worn = { LEATHERS, KNIFE } };
	const std::vector<Held> copy{ Item(LEATHERS, true, true), Item(KNIFE, true, false) };
	const auto              first = DressOutfit(owner, copy);
	CHECK(first.Empty());
	const auto matched = RolledGear::Matched(owner, copy, first);
	CHECK((matched == List{ LEATHERS, KNIFE }));
	// A player pickpockets the knife. Its next look (2 s on) or dressing gives nothing back.
	std::vector<Held> robbed{ Item(LEATHERS, true, true) };
	robbed[0].given = true;
	const auto next = DressOutfit(owner, robbed, matched);
	CHECK(next.give.empty());
	CHECK(next.Empty());
	// Without the matched items its own, the knife came back: the review's case.
	CHECK((DressOutfit(owner, robbed).give == List{ KNIFE }));
}

TEST("rolled gear: an item taken and given again is matched; one taken is not")
{
	const Owner owner{ .worn = { LEATHERS }, .carried = { GOGGLES } };
	Plan        plan;
	plan.take = { POOL_CUE, GOGGLES };
	plan.give = { GOGGLES };
	const std::vector<Held> copy{ Item(LEATHERS, true, true), Item(GOGGLES, true, true), Item(POOL_CUE, true, false) };
	CHECK((RolledGear::Matched(owner, copy, plan) == List{ LEATHERS, GOGGLES }));
}

TEST("rolled gear: what a copy was given is forgotten only when it died, not on a report that leaves its gear unsaid")
{
	RolledGear::Given book;
	constexpr std::uint32_t NPC = 0xFE000123;
	constexpr std::uint32_t REF = 0xFF000456;
	book.Set(NPC, AsRef(REF), { KNIFE });
	// The owner's NPC over the wire's bounds for a moment, alive here: kept.
	book.Report(NPC, false, false);
	CHECK((book.Of(NPC, AsRef(REF)) == List{ KNIFE }));
	// A report with its rolled gear: kept.
	book.Report(NPC, true, true);
	CHECK((book.Of(NPC, AsRef(REF)) == List{ KNIFE }));
	// Another reference (placed again): none.
	CHECK(book.Of(NPC, AsRef(0xFF000457)).empty());
	// Dead: forgotten.
	book.Report(NPC, false, true);
	CHECK(book.Of(NPC, AsRef(REF)).empty());
	book.Set(NPC, AsRef(REF), { KNIFE });
	book.Died(NPC);
	CHECK(book.Of(NPC, AsRef(REF)).empty());
	// Nothing given: no row.
	book.Set(NPC, AsRef(REF), {});
	CHECK(book.Of(NPC, AsRef(REF)).empty());
}

TEST("rolled gear: a death forgets what a copy was given whichever comes first, its owner's last report or the death")
{
	constexpr std::uint32_t NPC = 0xFE000124;
	constexpr std::uint32_t REF = 0x0001A2B3;  // a placed NPC: a cell's reset brings it back on the same reference
	// The owner's report without its gear comes first, our copy still alive: kept. The death follows (NpcSync::OnRemoteDeath,
	// or CheckRolled seeing our copy dead): forgotten.
	RolledGear::Given reportFirst;
	reportFirst.Set(NPC, AsRef(REF), { KNIFE, HARNESS });
	reportFirst.Report(NPC, false, false);
	CHECK((reportFirst.Of(NPC, AsRef(REF)) == List{ KNIFE, HARNESS }));
	reportFirst.Died(NPC);
	CHECK(reportFirst.Of(NPC, AsRef(REF)).empty());
	// Back with a fresh roll: the owner's knife is given again, as for any copy.
	const Owner owner{ .worn = { LEATHERS, KNIFE } };
	const auto  fresh = DressOutfit(owner, { Item(LEATHERS, true, true), Item(POOL_CUE, true, false) }, reportFirst.Of(NPC, AsRef(REF)));
	CHECK((fresh.give == List{ KNIFE }));
	// The death first, our copy dead when the report comes: forgotten either way.
	RolledGear::Given deathFirst;
	deathFirst.Set(NPC, AsRef(REF), { KNIFE });
	deathFirst.Died(NPC);
	deathFirst.Report(NPC, false, true);
	CHECK(deathFirst.Of(NPC, AsRef(REF)).empty());
}

TEST("rolled gear: a copy given up on loses the engine's last roll on top, never its last marked item")
{
	const Owner owner{ .worn = { HARNESS, KNIFE } };
	// The owner's harness went in marked; the engine still rolled goggles and leathers on top.
	Plan full;
	full.take = { GOGGLES, LEATHERS };
	std::vector<Held> copy{ Item(HARNESS, true, true), Item(KNIFE, true, false), Item(GOGGLES, true, true), Item(LEATHERS, false, true) };
	const auto        left = RolledGear::Leftovers(full, owner, copy);
	CHECK((left.take == List{ GOGGLES, LEATHERS }));
	CHECK(left.give.empty());
	CHECK(left.equip.empty());
	// Its harness unmarked and swapped in the full plan: the swap isn't done, and the goggles and leathers are the only
	// marked items, so they stay (with none, the engine would roll again).
	Plan swap;
	swap.take = { GOGGLES, LEATHERS, HARNESS };
	swap.give = { HARNESS };
	swap.outfit = { HARNESS };
	copy[0].outfit = false;
	const auto kept = RolledGear::Leftovers(swap, owner, copy);
	CHECK(kept.take.empty());
	CHECK(kept.give.empty());
	// A copy with no marks at all (armor from its inventory's lists): what the owner lacks goes.
	const std::vector<Held> plain{ Item(HARNESS, true, false), Item(POOL_CUE, false, false) };
	Plan                    some;
	some.take = { POOL_CUE };
	CHECK((RolledGear::Leftovers(some, owner, plain).take == List{ POOL_CUE }));
}

TEST("rolled gear: companions and settlers keep their own gear, a settler not linked here included")
{
	CHECK(RolledGear::Dressable({}));  // a raider
	CHECK(!RolledGear::Dressable({ .ourCompanion = true }));
	CHECK(!RolledGear::Dressable({ .friendsCompanion = true }));
	CHECK(!RolledGear::Dressable({ .benchLinked = true }));
	// The host's beacon recruit: Spawns placed our copy with no workbench link.
	CHECK(!RolledGear::Dressable({ .settlerSpawn = true }));
	// A plugin's settler at a settlement this game hasn't linked.
	CHECK(!RolledGear::Dressable({ .workshopNpc = true }));
}

TEST("rolled gear: the mark given is the one the engine marked the copy's items with")
{
	constexpr std::uint32_t SLEEP_OUTFIT = 0x0010000A;
	constexpr std::uint32_t SCRIPT_OUTFIT = 0x0010000B;
	constexpr std::uint32_t TEMPLATE_OUTFIT = 0x0010000C;
	const RolledGear::Outfits raider{ .def = RAIDER_OUTFIT, .sleep = SLEEP_OUTFIT };
	CHECK(RolledGear::MarkOutfit(raider, {}) == RAIDER_OUTFIT);
	CHECK(RolledGear::MarkOutfit(raider, { RAIDER_OUTFIT }) == RAIDER_OUTFIT);
	// Asleep: its sleep outfit's items are marked, but the engine looks for the default's when it wakes.
	CHECK(RolledGear::MarkOutfit(raider, { SLEEP_OUTFIT }) == RAIDER_OUTFIT);
	// Marked with another outfit and none with its own (a script's SetOutfit): that one.
	CHECK(RolledGear::MarkOutfit(raider, { SLEEP_OUTFIT, SCRIPT_OUTFIT }) == SCRIPT_OUTFIT);
	CHECK(RolledGear::MarkOutfit(raider, { SCRIPT_OUTFIT, RAIDER_OUTFIT }) == RAIDER_OUTFIT);
	// No default of its own: its template's.
	CHECK(RolledGear::MarkOutfit({ .templated = TEMPLATE_OUTFIT }, {}) == TEMPLATE_OUTFIT);
	CHECK(RolledGear::MarkOutfit({ .def = RAIDER_OUTFIT, .templated = TEMPLATE_OUTFIT }, {}) == RAIDER_OUTFIT);
	// No outfit at all: no mark (the engine rolls nothing again).
	CHECK(RolledGear::MarkOutfit({}, {}) == 0);
	CHECK(RolledGear::MarkOutfit({ .sleep = SLEEP_OUTFIT }, { SLEEP_OUTFIT }) == 0);
}

TEST("rolled gear: a piece the owner only carries that carries another outfit's mark is swapped too, not taken off")
{
	const Owner owner{ .worn = { LEATHERS }, .carried = { GOGGLES } };
	auto        goggles = Item(GOGGLES, true, false);
	goggles.otherMark = true;  // its sleep outfit's
	const auto plan = DressOutfit(owner, { Item(LEATHERS, true, true), goggles });
	CHECK((plan.take == List{ GOGGLES }));
	CHECK((plan.give == List{ GOGGLES }));
	CHECK(plan.unequip.empty());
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

// --- the second rig run (2026-11-29, at 12b6630) ---------------------------------------------------------------------

namespace
{
	constexpr std::uint32_t LASER_GUN = 0x0001100D;  // hands: no raider list gives it (a gunner's or a soldier's gun)

	// A copy's throwable of its own lists (Held::spent), a_count of it.
	Held Throwable(std::uint32_t a_item, std::uint32_t a_count, bool a_given = false)
	{
		Held held{ a_item, false };
		held.count = a_count;
		held.spent = true;
		held.given = a_given;
		return held;
	}
}

TEST("rolled gear: a raider that picked up a laser gun in its owner's game keeps its own pipe gun here, and says so")
{
	// The rig's raider scum: its owner's wore a laser gun none of its lists can give (a dead gunner's) and carried the pipe
	// gun its roll gave it; our copy wore its own pipe gun. Not given (a gun picked up would be had twice), so the copy keeps
	// its own in that slot: no take, no give, nothing taken off.
	const Owner             owner{ .worn = { LEATHERS, LASER_GUN }, .carried = { PIPE_GUN } };
	const std::vector<Held> copy{ { LEATHERS, true }, { PIPE_GUN, true } };
	const auto              reach = RaiderReach();
	CHECK(!reach.Has(LASER_GUN));
	CHECK(Dress(owner, copy).Empty());
	// `gear` names it: what the owner's NPC came by in play, not a dressing gone wrong.
	const auto has = [&](std::uint32_t a_item) { return reach.Has(a_item); };
	CHECK((RolledGear::Unrolled(owner, copy, has) == List{ LASER_GUN }));
	// One the copy holds too (both picked one up, or a unique both have) is not named; nor is anything its lists give.
	CHECK(RolledGear::Unrolled(owner, { { LEATHERS, true }, { LASER_GUN, false } }, has).empty());
	CHECK(RolledGear::Unrolled({ .worn = { LEATHERS, KNIFE }, .carried = { PIPE_GUN } }, {}, has).empty());
	// Worn and carried both looked at, each once.
	CHECK((RolledGear::Unrolled({ .worn = { COMBAT_SUIT, LASER_GUN }, .carried = { LASER_GUN } }, {}, has) == List{ COMBAT_SUIT, LASER_GUN }));
}

TEST("rolled gear: a molotov its owner's NPC threw is gone from the copy, even one the copy matched or was given")
{
	// The rig's corpses: the owner's raider threw its molotovs; our copy, whose molotov had matched the owner's at its first
	// dressing (its own from then on), kept two, and its corpse held two molotovs the owner's lacked.
	const Owner owner{ .worn = { LEATHERS, KNIFE } };
	const auto  plan = DressOutfit(owner, { Item(LEATHERS, true, true), Item(KNIFE, true, false), Throwable(MOLOTOV, 2, true) }, { KNIFE, MOLOTOV });
	CHECK((plan.take == List{ MOLOTOV }));
	CHECK(plan.give.empty());
	CHECK(plan.trim.empty());
	// One its lists can't give (a quest's grenade, a player's gift) is not the roll's: left.
	auto gift = Throwable(MOLOTOV, 2, true);
	gift.spent = false;
	CHECK(DressOutfit(owner, { Item(LEATHERS, true, true), Item(KNIFE, true, false), gift }, { KNIFE, MOLOTOV }).take.empty());
	// A quest's: left.
	auto quest = Throwable(MOLOTOV, 2, true);
	quest.quest = true;
	CHECK(DressOutfit(owner, { Item(LEATHERS, true, true), Item(KNIFE, true, false), quest }, { KNIFE, MOLOTOV }).take.empty());
}

TEST("rolled gear: a copy holds no more of a throwable than its owner's NPC, and is never given more for a count")
{
	Owner owner{ .worn = { LEATHERS, KNIFE }, .carried = { MOLOTOV } };
	owner.counts = { { MOLOTOV, 1 } };
	const std::vector<Held> three{ Item(LEATHERS, true, true), Item(KNIFE, true, false), Throwable(MOLOTOV, 3) };
	const auto              plan = DressOutfit(owner, three);
	CHECK(plan.take.empty());
	CHECK(plan.give.empty());
	REQUIRE(plan.trim.size() == 1u);
	CHECK(plan.trim[0].item == MOLOTOV);
	CHECK(plan.trim[0].count == 2u);
	CHECK(plan.Changes());
	// Its moves: two of them taken, after the gives and the takes, the rest of its stacks kept.
	const auto moves = RolledGear::Order(plan);
	REQUIRE(moves.size() == 1u);
	CHECK(moves[0].kind == RolledGear::Move::Kind::kTake);
	CHECK(moves[0].item == MOLOTOV);
	CHECK(moves[0].count == 2u);
	CHECK(!moves[0].spare);
	// As many as the owner's, or fewer: nothing (a pickpocketed one never comes back).
	owner.counts = { { MOLOTOV, 3 } };
	CHECK(DressOutfit(owner, three).Empty());
	owner.counts = { { MOLOTOV, 5 } };
	CHECK(DressOutfit(owner, three).Empty());
	// No count said (an older report): left as it is.
	owner.counts.clear();
	CHECK(DressOutfit(owner, three).Empty());
	// The leftovers of a copy given up on hold no more than the owner's either.
	owner.counts = { { MOLOTOV, 1 } };
	const auto left = RolledGear::Leftovers(plan, owner, three);
	REQUIRE(left.trim.size() == 1u);
	CHECK(left.trim[0].count == 2u);
}

TEST("rolled gear: what a dressing put on a moment ago is not put on again by the next one")
{
	// The rig's gunner: its first dressing put on its owner's armor and took its gun away; the second, 300 ms later, found
	// the armor not on yet (a queued equip lands a moment later) and put it on again.
	const Owner                        owner{ .worn = { LEATHERS, KNIFE } };
	std::vector<Held>                  copy{ Item(LEATHERS, false, true), Item(KNIFE, true, false) };
	RolledGear::Landing                landing;
	constexpr std::uint32_t            REF = 0xFF000801;
	const RolledGear::Landing::Clock::time_point t0{ std::chrono::seconds{ 100 } };
	const auto                         first = DressOutfit(owner, copy);
	CHECK((first.equip == List{ LEATHERS }));
	for (const auto item : first.equip) {
		landing.Note(REF, item, t0);
	}
	// 300 ms on: not on yet as the copy is read, but put on already.
	auto soon = copy;
	landing.Apply(REF, soon, t0 + std::chrono::milliseconds{ 300 });
	CHECK(DressOutfit(owner, soon).Empty());
	// Without the book, it was put on again: the rig's case.
	CHECK((DressOutfit(owner, copy).equip == List{ LEATHERS }));
	// Another copy's notes are not this one's.
	auto other = copy;
	landing.Apply(REF + 1, other, t0 + std::chrono::milliseconds{ 300 });
	CHECK((DressOutfit(owner, other).equip == List{ LEATHERS }));
	// Still not on once it should have landed: the engine refused it, and the next dressing asks again.
	auto late = copy;
	landing.Apply(REF, late, t0 + RolledGear::Landing::LANDS);
	CHECK((DressOutfit(owner, late).equip == List{ LEATHERS }));
	// Bounded: past MAX_COPIES the old notes go first.
	for (std::uint32_t i = 0; i < RolledGear::Landing::MAX_COPIES + 10; ++i) {
		landing.Note(0xFF100000 + i, LEATHERS, t0 + std::chrono::seconds{ 10 });
	}
	CHECK(landing.Size() <= RolledGear::Landing::MAX_COPIES);
	CHECK(!landing.Pending(REF, LEATHERS, t0 + std::chrono::seconds{ 10 }));
}

// --- a gun matched or given is put away when the owner's NPC draws another (rig 2026-12-05, Johnny D. at the Atom Cats') --
namespace
{
	Held Given(std::uint32_t a_item, bool a_worn)
	{
		Held held{ a_item, a_worn };
		held.given = true;
		return held;
	}

	// Equipment::PlanRolled's dressing for a copy whose a_given are its own (Rollable), a_inFrame its wearable in a frame.
	Plan DressGiven(const Owner& a_owner, const std::vector<Held>& a_copy, const List& a_given, bool a_inFrame = false)
	{
		const auto reach = RaiderReach();
		const auto wearable = [&](std::uint32_t a_item) { return Wearable(a_item) && (!a_inFrame || GearPlan::InHands(SlotsOf(a_item))); };
		return RolledGear::Make(a_owner, a_copy, [&](std::uint32_t a_item) { return RolledGear::Rollable(reach, a_given, a_item); }, wearable, SlotsOf, InHand, Here, NoOutfit);
	}

	RolledGear::Unexplained Odd(const Owner& a_owner, const std::vector<Held>& a_copy, const List& a_given)
	{
		const auto reach = RaiderReach();
		return RolledGear::Unexplain(a_owner, a_copy, [&](std::uint32_t a_item) { return RolledGear::Rollable(reach, a_given, a_item); },
			[&](std::uint32_t a_item) { return reach.Has(a_item); }, Wearable, SlotsOf);
	}
}

TEST("rolled gear: the owner's NPC swaps its matched gun for another: ours is put away, the new one given and drawn")
{
	// Both games rolled the pipe gun: the first dressing changed nothing and made it the copy's own (Matched).
	const Owner             before{ .worn = { LEATHERS, PIPE_GUN } };
	const std::vector<Held> copy{ { LEATHERS, true }, { PIPE_GUN, true } };
	CHECK(DressGiven(before, copy, {}).Empty());
	const auto matched = RolledGear::Matched(before, copy, {});
	CHECK((matched == List{ LEATHERS, PIPE_GUN }));
	// The host's Johnny D. was given a knife and drew it, the pipe gun gone (console removeitem). Our copy's pipe gun is its
	// own now: kept in its pockets, never taken, but taken off; the knife (its lists give one) is given and put on.
	const Owner             after{ .worn = { LEATHERS, KNIFE } };
	const std::vector<Held> ours{ Given(LEATHERS, true), Given(PIPE_GUN, true) };
	const auto              plan = DressGiven(after, ours, matched);
	CHECK(plan.take.empty());
	CHECK((plan.unequip == List{ PIPE_GUN }));
	CHECK((plan.give == List{ KNIFE }));
	CHECK((plan.equip == List{ KNIFE }));
	// The same in a power armor frame (its gun is in its hands there).
	const auto inFrame = DressGiven(after, ours, matched, true);
	CHECK((inFrame.unequip == List{ PIPE_GUN }));
	CHECK((inFrame.give == List{ KNIFE }));
	CHECK((inFrame.equip == List{ KNIFE }));
	// Dressed: the knife is its own too, and nothing more is done.
	const List              both{ KNIFE, LEATHERS, PIPE_GUN };
	const std::vector<Held> dressed{ Given(LEATHERS, true), Given(PIPE_GUN, false), Given(KNIFE, true) };
	CHECK(DressGiven(after, dressed, both).Empty());
	CHECK(Odd(after, dressed, both).Empty());
	// Back to the pipe gun: the knife off, the pipe gun on, nothing given or taken.
	const auto back = DressGiven(before, dressed, both);
	CHECK(back.take.empty());
	CHECK(back.give.empty());
	CHECK((back.unequip == List{ KNIFE }));
	CHECK((back.equip == List{ PIPE_GUN }));
}

TEST("rolled gear: the owner's NPC draws the other gun it carries: ours draws it too")
{
	const Owner             owner{ .worn = { LEATHERS, KNIFE }, .carried = { PIPE_GUN } };
	const List              given{ KNIFE, LEATHERS, PIPE_GUN };
	const std::vector<Held> copy{ Given(LEATHERS, true), Given(PIPE_GUN, true), Given(KNIFE, false) };
	const auto              plan = DressGiven(owner, copy, given);
	CHECK(plan.take.empty());
	CHECK(plan.give.empty());
	CHECK((plan.unequip == List{ PIPE_GUN }));
	CHECK((plan.equip == List{ KNIFE }));
}

TEST("rolled gear: a given gun stays drawn where the owner's new one can't be had here, and a marked piece stays on")
{
	// A player pickpocketed the knife it was given: never given again, so the copy keeps its pipe gun drawn.
	const Owner             owner{ .worn = { LEATHERS, KNIFE } };
	const List              given{ KNIFE, LEATHERS, PIPE_GUN };
	const std::vector<Held> robbed{ Given(LEATHERS, true), Given(PIPE_GUN, true) };
	CHECK(DressGiven(owner, robbed, given).Empty());
	CHECK(Odd(owner, robbed, given).Empty());
	// A gun no list here gives: the same (Unrolled's).
	constexpr std::uint32_t LASER = 0x0001100D;
	CHECK(DressGiven({ .worn = { LEATHERS, LASER } }, robbed, given).Empty());
	// An armor piece of its outfit's, given or matched: the engine would put it back on, so it stays on.
	Held marked = Given(HARNESS, true);
	marked.outfit = true;
	CHECK(DressGiven({ .worn = { PIPE_GUN } }, { marked, Given(PIPE_GUN, true) }, { HARNESS, PIPE_GUN }).unequip.empty());
}

TEST("rolled gear: gear's match says no for a copy holding another gun than its owner's when a dressing would change nothing")
{
	// Make before the fix: the matched pipe gun kept the hands, the plan was empty, and `gear` said match=yes on the rig
	// across 35 guns. Unexplain names it whatever Make plans.
	const Owner             owner{ .worn = { LEATHERS, KNIFE } };
	const List              matched{ LEATHERS, PIPE_GUN };
	const std::vector<Held> copy{ Given(LEATHERS, true), Given(PIPE_GUN, true) };
	const auto              odd = Odd(owner, copy, matched);
	CHECK((odd.lacks == List{ KNIFE }));
	CHECK((odd.extra == List{ PIPE_GUN }));
	// The owner's NPC with no gun at all: the copy's drawn one is extra (and Make puts it away).
	const Owner unarmed{ .worn = { LEATHERS } };
	CHECK((Odd(unarmed, copy, matched).extra == List{ PIPE_GUN }));
	CHECK((DressGiven(unarmed, copy, matched).unequip == List{ PIPE_GUN }));
	// What a rule explains is not named: a gun no list gives (its own, kept), the owner's gun that can't be had here, a
	// power armor piece, a quest's item.
	const Owner             laser{ .worn = { LEATHERS, 0x0001100D }, .carried = { PIPE_GUN } };
	const std::vector<Held> ownPipe{ { LEATHERS, true }, { PIPE_GUN, true } };
	CHECK(Odd(laser, ownPipe, {}).Empty());
	const std::vector<Held> suit{ { COMBAT_SUIT, true }, { KNIFE, true } };
	CHECK(Odd({ .worn = { LEATHERS, KNIFE } }, suit, {}).Empty());
	CHECK(Odd({ .worn = { T45_HELMET, KNIFE } }, { { KNIFE, true } }, {}).Empty());
	Held quest{ GOGGLES, true };
	quest.quest = true;
	CHECK(Odd({ .worn = { KNIFE } }, { quest, { KNIFE, true } }, {}).Empty());
	// A plain match.
	CHECK(Odd({ .worn = { LEATHERS, KNIFE } }, { { LEATHERS, true }, { KNIFE, true } }, {}).Empty());
	// Ours not dressed yet (the plan would): named too, so a dressing that never came is not a match either.
	const auto undressed = Odd({ .worn = { LEATHERS, KNIFE } }, { { HARNESS, true }, { POOL_CUE, true } }, {});
	CHECK((undressed.lacks == List{ LEATHERS, KNIFE }));
	CHECK((undressed.extra == List{ HARNESS, POOL_CUE }));
}
