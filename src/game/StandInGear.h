#pragma once

#include "Protocol.h"
#include "game/ArmorFrames.h"
#include "game/AttackKind.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <tuple>
#include <vector>

// What a friend wears and holds, as their stand-in is dressed in it. Kept free of the game so it can be tested.
// Their game reports their gear (once a second, when it changed: a gun swapped, a hat taken off, the last grenade of a
// kind thrown). Every report used to strip the stand-in and dress it again from scratch, and have it put its gun away
// and draw it again: the friend's shots went silent for a second or more mid-fight over a hat or a grenade, and a game
// that sent the same list over and over had everyone else strip and redress its stand-in every frame.
// Now a stand-in is dressed afresh only when it needs it (new, in or out of its power armor frame, or the engine put
// the NPC's own outfit back on it); a change while it is dressed is put on over what it wears, at most once a
// CHANGE_GAP, and the gun is drawn again only when the weapons they hold changed.
// Each item goes on built with the mods their copy carries (Protocol::ItemMods): given by the console's additem, it came
// with the item's object template rolled for this game's level, and a stock 10mm showed up with a long barrel.
namespace StandInGear
{
	using Clock = std::chrono::steady_clock;

	// Changes to a dressed stand-in are put on at most this often (their game reports once a second): reports closer
	// together are put on together.
	constexpr auto CHANGE_GAP = std::chrono::seconds(1);
	// The game sometimes puts the NPC's own outfit back on a stand-in (when its inventory is set up late, or its 3D
	// reloads). What a dressed stand-in wears is looked at this often, and it is dressed afresh when it is not what it
	// was dressed in, at most MAX_FIXES times in a row: one the engine keeps undressing is left as it is.
	constexpr auto CHECK_INTERVAL = std::chrono::seconds(3);
	constexpr int  MAX_FIXES = 3;
	// A gun in the stand-in's hand whose copy carries other mods than theirs (they swapped their 10mm for another 10mm) is
	// taken away in one dressing and its new copy given in another, this long after (TookAway): taken away, given and
	// equipped in the same frame, the same weapon's 3D was rebuilt half-assembled, its receiver, grip and magazine
	// floating apart around the hand. Shorter than Puppets::RedrawWeapon's wait, so the new copy is drawn as before.
	constexpr auto REGIVE_GAP = std::chrono::milliseconds(300);

	struct Gear
	{
		std::vector<std::uint32_t> items;            // what they wear and hold (base forms), as last reported, in their inventory's order
		std::vector<Protocol::ItemMods> mods;        // the mods on those of them that carry any, by item
		bool                       has = false;      // reported at all
		bool                       dressed = false;  // the stand-in was dressed afresh for what it wears now
		bool                       changed = false;  // they reported a change since: put on over what it wears
		std::vector<std::uint32_t> worn;             // what it was dressed in last
		std::vector<Protocol::ItemMods> wornMods;    // and their mods
		Clock::time_point          wornAt{};         // when
		ArmorFrames::Dress         dress = ArmorFrames::Dress::kClothes;  // how the stand-in was dressed last frame
		Clock::time_point          checkAt{};        // when what it wears is looked at next
		int                        fixes = 0;        // dressed afresh in a row for wearing something else
		std::optional<Clock::time_point> regiveAt;   // a gun taken away to be given again (TookAway): put on again then
	};

	// The mods their copy of the item carries, or nullptr: none on record.
	inline const Protocol::ItemMods* ModsOf(const std::vector<Protocol::ItemMods>& a_mods, std::uint32_t a_item)
	{
		const auto it = std::ranges::find(a_mods, a_item, &Protocol::ItemMods::item);
		return it != a_mods.end() ? &*it : nullptr;
	}

	// The same mods, in whatever order the engine keeps them.
	inline bool SameMods(std::vector<Protocol::ItemMod> a_one, std::vector<Protocol::ItemMod> a_other)
	{
		const auto key = [](const Protocol::ItemMod& a_mod) { return std::tuple{ a_mod.mod, a_mod.index, a_mod.rank }; };
		std::ranges::sort(a_one, {}, key);
		std::ranges::sort(a_other, {}, key);
		return a_one == a_other;
	}

	// The same items, in whatever order (each once in either list).
	inline bool SameItems(std::vector<std::uint32_t> a_one, std::vector<std::uint32_t> a_other)
	{
		std::ranges::sort(a_one);
		std::ranges::sort(a_other);
		return a_one == a_other;
	}

	// The item index of an instance extra that names no template combination. Its mods count all the same: the engine
	// applies them unless the extra has neither mods nor an index (+24A680, ID 2189042). A modded piece whose record has
	// no object template reads so after every load of a save (+24A240, ID 2189039: an index the record has no combination
	// for becomes this), and a mod's armor often has none.
	constexpr std::uint16_t NO_TEMPLATE = 0xFFFF;

	// What of their copy's mods the stand-in's copy is built with here (Equipment::Give). a_resolves(mod): whether this
	// game has the mod; one from a plugin it hasn't (another load order, a plugin the host ignores) is left off.
	// Nothing, when they have none on record or none of their mods is here: the copy is then given the item's default
	// combination, as with nothing on record. Mods with no template combination named (NO_TEMPLATE) are built like any
	// others: leaving them off lost the look of a layering mod's clothes once their owner had loaded a save. The stand-in's copy is checked
	// against this, not against everything they listed: a copy built without a mod it cannot have would never match,
	// and its gun was taken away and given again (and left holstered) on every dressing, for a hat.
	template <class Resolves>
	std::optional<Protocol::ItemMods> Buildable(const Protocol::ItemMods* a_theirs, Resolves&& a_resolves)
	{
		if (!a_theirs) {
			return std::nullopt;
		}
		Protocol::ItemMods out{ a_theirs->item, a_theirs->templateIndex, {} };
		std::ranges::copy_if(a_theirs->mods, std::back_inserter(out.mods), [&](const Protocol::ItemMod& a_mod) { return a_resolves(a_mod.mod); });
		if (out.mods.empty()) {
			return std::nullopt;
		}
		return out;
	}

	// Whether their copy is on record as a plain one: no instance extra with mods, no template combination named
	// (Equipment::ReadMods says so for a worn piece with an object template). Such a copy is given without the engine's
	// default combination, which a game may have armored where theirs is base (a Raider chest piece).
	inline bool IsPlain(const Protocol::ItemMods* a_theirs)
	{
		return a_theirs && a_theirs->templateIndex == NO_TEMPLATE && a_theirs->mods.empty();
	}

	// The enchantments (object effects) the stand-in's copy of an item comes with: the ones its instance data lists, which is
	// where an object mod puts the effect it adds (a legendary's, or a plugin's own). A friend's effects run in their own
	// game, on them; on the stand-in here they would run in ours, and an effect a plugin wrote for whoever wears the armor
	// as "the player" acts on our player here. A Nexus report had a stray chest and right arm piece on a player, in no
	// Pip-Boy and holding those slots, whenever a friend's stand-in in an armor with a certain torso mod was near, and gone
	// as it left; changing the torso mod ended it. A mod's look, rating, keywords and actor values stay on the stand-in
	// (they act on it alone); its effect is the one thing that can reach anyone else, a script's on "the player", a
	// cloak's on whoever stands near, slow time's on the whole game. So the stand-in's copy goes without those effects
	// (docs/DESIGN.md: a hit on a stand-in is resisted by its armor, not by their legendary effects).
	struct Enchantment
	{
		bool          present = true;    // a listed entry that names one (a null one is left as it is)
		std::int32_t  castingType = 0;   // EnchantmentItem::Data, as AttackKind keeps them
		std::int32_t  delivery = 0;
		bool          explodes = false;  // one of its effects sets off an explosion (MuzzleFlash::GunEnchantmentExplodes)
	};

	// Whether the stand-in's copy keeps this one. Armor keeps none. A gun keeps what the shot replay reads: what lands on a
	// hit (AttackKind::EnchantmentOnHit; a stand-in's shots hit no one, InertImpact) and what sets off an explosion; a
	// constant effect on the one holding it (a Bloodied or Nocturnal legendary, a recon scope's marking, a plugin's own) acts
	// on its wielder alone and is left off, which no reading of the replay's sees.
	constexpr bool Keeps(bool a_armor, const Enchantment& a_enchantment)
	{
		if (!a_enchantment.present) {
			return true;
		}
		if (a_armor) {
			return false;
		}
		return AttackKind::EnchantmentOnHit(a_enchantment.castingType, a_enchantment.delivery) || a_enchantment.explodes;
	}

	// What is done to the copy's list.
	enum class Effects
	{
		kKeep,    // nothing to leave off
		kErase,   // the copy's own list: those left off are taken out of it
		kDetach,  // the list is the base form's own (the engine left the copy pointing at it) and none of it stays: the copy
		          // lets go of it, the list untouched, as it is every copy's of that item, our player's too
		kShared,  // the base form's own list, some of it to stay: left as it is (said in the log), never edited
	};

	struct EffectsPlan
	{
		Effects                  what = Effects::kKeep;
		std::vector<std::size_t> off;  // the entries left off, by index, highest first (taken out in that order)
	};

	// a_armor: the item is armor (else a gun). a_list: the enchantments its copy's instance data lists, in order.
	// a_baseList: that list is the base form's own.
	inline EffectsPlan PlanEffects(bool a_armor, const std::vector<Enchantment>& a_list, bool a_baseList)
	{
		EffectsPlan plan;
		for (std::size_t i = a_list.size(); i-- > 0;) {
			if (!Keeps(a_armor, a_list[i])) {
				plan.off.push_back(i);
			}
		}
		if (plan.off.empty()) {
			return plan;
		}
		if (!a_baseList) {
			plan.what = Effects::kErase;
		} else if (plan.off.size() == a_list.size()) {
			plan.what = Effects::kDetach;
		} else {
			plan.what = Effects::kShared;
			plan.off.clear();
		}
		return plan;
	}

	// How the stand-in gets one item of theirs.
	enum class Copy
	{
		kKeep,     // the copy it has will do
		kGive,     // it has none: given one built with their mods (or the item's default combination, none on record)
		kReplace,  // its copy carries other mods: taken away, and one built with theirs given (a gun in its hand: later, TakeAwayFirst)
	};

	// a_theirs: the mods on their copy that go on here (Buildable), or nullptr. a_ours: the mods on the stand-in's copy, or nullopt when it
	// has none (a copy without an instance extra carries no mods). With nothing on record whatever copy it has stays: a
	// copy cannot be checked against nothing. a_plain: theirs is on record as plain (IsPlain), so a copy with mods is
	// another one.
	inline Copy ChooseCopy(const Protocol::ItemMods* a_theirs, const std::optional<std::vector<Protocol::ItemMod>>& a_ours, bool a_plain = false)
	{
		if (!a_ours) {
			return Copy::kGive;
		}
		if (a_plain) {
			return a_ours->empty() ? Copy::kKeep : Copy::kReplace;
		}
		return a_theirs && !SameMods(a_theirs->mods, *a_ours) ? Copy::kReplace : Copy::kKeep;
	}

	// Whether a copy to be replaced is only taken away in this dressing, its new one given in a later one (REGIVE_GAP,
	// TookAway): a gun the stand-in has on and holds in its hand. Anything else is taken away and given at once.
	inline bool TakeAwayFirst(Copy a_copy, bool a_wearing, bool a_inHand)
	{
		return a_copy == Copy::kReplace && a_wearing && a_inHand;
	}

	// A report from their game. False when it is what they have on already, in whatever order: nothing to do. Mods of an
	// item not in the list are dropped, and new mods on an item they keep on are a change.
	// The items stay in the order given, their inventory's, which decides between pieces that want the same biped slot
	// (BipedTies.h). Another order alone is no change and never dresses the stand-in again: their inventory's order moves
	// when anything in it is used up, and their own body is not drawn again for that either. It is kept for the next time
	// the stand-in is dressed. An older game sends the list sorted, and its stand-in is dressed in that order, as before.
	inline bool Report(Gear& a_gear, std::vector<std::uint32_t> a_items, std::vector<Protocol::ItemMods> a_mods = {})
	{
		std::vector<std::uint32_t> items;
		for (const auto item : a_items) {
			if (!std::ranges::contains(items, item)) {
				items.push_back(item);
			}
		}
		std::erase_if(a_mods, [&](const Protocol::ItemMods& a_entry) { return !std::ranges::contains(items, a_entry.item); });
		std::ranges::stable_sort(a_mods, {}, &Protocol::ItemMods::item);
		a_mods.erase(std::ranges::unique(a_mods, {}, &Protocol::ItemMods::item).begin(), a_mods.end());
		const bool same = a_gear.has && SameItems(a_gear.items, items) && a_gear.mods == a_mods;
		a_gear.items = std::move(items);
		if (same) {
			return false;
		}
		a_gear.mods = std::move(a_mods);
		a_gear.has = true;
		// Back to what the stand-in has on (a change and its undoing within the gap) is nothing to put on.
		a_gear.changed = a_gear.dressed && (!SameItems(a_gear.items, a_gear.worn) || a_gear.mods != a_gear.wornMods);
		a_gear.fixes = 0;
		return true;
	}

	// The stand-in is to be dressed afresh: a new one, one that got into or out of its frame, or one the engine dressed
	// in its own outfit again.
	inline void Redress(Gear& a_gear)
	{
		a_gear.dressed = false;
	}

	// A new stand-in was placed for them: out of any frame, dressed afresh as soon as its 3D is in.
	inline void Placed(Gear& a_gear)
	{
		Redress(a_gear);
		a_gear.dress = ArmorFrames::Dress::kClothes;
		a_gear.fixes = 0;
	}

	// It climbed out of its frame in the clothes it had under it: they are put on over what it wears, never emptied first
	// (Equipment::Apply showed it naked for a frame). Its gun is drawn again: its 3D is new.
	inline void ClimbedOut(Gear& a_gear)
	{
		a_gear.dress = ArmorFrames::Dress::kClothes;
		a_gear.dressed = true;
		a_gear.changed = true;
		a_gear.worn.clear();
		a_gear.wornMods.clear();
		a_gear.wornAt = {};
		a_gear.fixes = 0;
		a_gear.regiveAt.reset();
	}

	// The dressing just done took a gun away to give its new copy later (TakeAwayFirst): what they have on is put on again
	// REGIVE_GAP from now, whatever else is due.
	inline void TookAway(Gear& a_gear, Clock::time_point a_now)
	{
		a_gear.regiveAt = a_now + REGIVE_GAP;
	}

	enum class Step
	{
		kNone,
		kDress,   // dressed afresh (Equipment::Apply, or WearInArmor in its frame), its gun drawn again
		kChange,  // their change put on over what it wears (Equipment::Wear, or WearInArmor in its frame)
	};

	inline Step Next(const Gear& a_gear, Clock::time_point a_now)
	{
		if (!a_gear.has) {
			return Step::kNone;
		}
		if (!a_gear.dressed) {
			return Step::kDress;
		}
		if (a_gear.regiveAt && a_now >= *a_gear.regiveAt) {
			return Step::kChange;  // the gun taken away comes back (TookAway)
		}
		return a_gear.changed && a_now - a_gear.wornAt >= CHANGE_GAP ? Step::kChange : Step::kNone;
	}

	// The weapons among a_items that are held in the hand (a_inHand: not a grenade or mine, which the owner's game counts
	// as worn while it has one), sorted.
	template <class InHand>
	std::vector<std::uint32_t> HandWeapons(const std::vector<std::uint32_t>& a_items, InHand&& a_inHand)
	{
		std::vector<std::uint32_t> out;
		for (const auto item : a_items) {
			if (a_inHand(item)) {
				out.push_back(item);
			}
		}
		std::ranges::sort(out);
		return out;
	}

	// Whether a stand-in showing a_shown wears a_wanted, what it was dressed in (both as an NPC's inventory shows worn
	// items, in any order). The same items, or, when a_wanted names more than one weapon in the hand, which no one can hold:
	// everything else, and one of those weapons. Such a list came from a game that reported a stale equipped flag beside
	// the gun its player held (fixed in the sender since, GearReport; an older game still sends it). Dressing the stand-in
	// again could never do better, and put its gun away each time: the check found it "not wearing their gear" three times
	// over after every change of theirs, and their shots showed no trail meanwhile.
	template <class InHand>
	bool Wears(const std::vector<std::uint32_t>& a_shown, const std::vector<std::uint32_t>& a_wanted, InHand&& a_inHand)
	{
		if (SameItems(a_shown, a_wanted)) {
			return true;
		}
		const auto wantedHands = HandWeapons(a_wanted, a_inHand);
		if (wantedHands.size() < 2) {
			return false;
		}
		const auto shownHands = HandWeapons(a_shown, a_inHand);
		if (shownHands.size() != 1 || !std::ranges::binary_search(wantedHands, shownHands.front())) {
			return false;
		}
		const auto rest = [&](const std::vector<std::uint32_t>& a_items) {
			std::vector<std::uint32_t> out;
			std::ranges::copy_if(a_items, std::back_inserter(out), [&](std::uint32_t a_item) { return !a_inHand(a_item); });
			std::ranges::sort(out);
			return out;
		};
		return rest(a_shown) == rest(a_wanted);
	}

	// The step done. Whether the stand-in puts its gun away and draws it again (Puppets::RedrawWeapon): always when
	// dressed afresh (its weapon was taken off it), and after a change only when the weapons in hand changed, or the mods
	// on one of them (its copy is replaced by one built with the new mods; mods no longer on record leave its copy as it is).
	template <class InHand>
	bool Done(Gear& a_gear, Step a_step, Clock::time_point a_now, InHand&& a_inHand)
	{
		const auto hand = HandWeapons(a_gear.items, a_inHand);
		const bool remodded = std::ranges::any_of(hand, [&](std::uint32_t a_item) {
			const auto before = ModsOf(a_gear.wornMods, a_item);
			const auto after = ModsOf(a_gear.mods, a_item);
			return after && (!before || !SameMods(before->mods, after->mods));
		});
		const bool redraw = a_step == Step::kDress || HandWeapons(a_gear.worn, a_inHand) != hand || remodded;
		a_gear.worn = a_gear.items;
		a_gear.wornMods = a_gear.mods;
		a_gear.wornAt = a_now;
		a_gear.dressed = true;
		a_gear.changed = false;
		a_gear.regiveAt.reset();
		return redraw;
	}

	// How their gear goes on the stand-in this frame. Each is given what they have on, as the stand-in is dressed
	// (ArmorFrames::Wears).
	enum class Put
	{
		kNone,
		kApply,        // emptied and dressed (Equipment::Apply)
		kWear,         // put on over what it wears (Equipment::Wear)
		kWearInArmor,  // in its frame: their pieces and weapons put on, its inventory left as it is (Equipment::WearInArmor)
	};

	struct Dressing
	{
		Put  put = Put::kNone;
		bool change = false;  // a change they reported, put on over what it wore
		bool redraw = false;  // then its gun is put away and drawn again (Puppets::RedrawWeapon)
		bool refit = false;   // the check found it in something else than it was dressed in: dressed afresh next frame
	};

	// One frame of dressing a stand-in, dressed as the engine has it (ArmorFrames::ChooseDress), with or without its 3D.
	// a_inHand: whether an item is a weapon held in the hand (see HandWeapons). a_wears(items): whether the stand-in wears
	// those items, dressed so; asked only when the check is due. RemotePlayers::Update does what this returns.
	// A new dress (into or out of its frame) is dressed afresh; waiting for the power armor skeleton nothing is put on or
	// looked at; without its 3D neither. A dressing due (afresh, or a change after the gap) comes before the check, and
	// the check looks for what it was dressed in, not for a change still waiting for the gap.
	template <class InHand, class Wears>
	Dressing Dress(Gear& a_gear, ArmorFrames::Dress a_dress, bool a_has3D, Clock::time_point a_now, InHand&& a_inHand, Wears&& a_wears)
	{
		Dressing out;
		if (a_dress != a_gear.dress) {
			a_gear.dress = a_dress;
			Redress(a_gear);
		}
		if (a_dress == ArmorFrames::Dress::kWait || !a_has3D) {
			return out;
		}
		if (const auto step = Next(a_gear, a_now); step != Step::kNone) {
			out.put = a_dress == ArmorFrames::Dress::kArmor ? Put::kWearInArmor : step == Step::kDress ? Put::kApply : Put::kWear;
			out.change = step == Step::kChange && a_gear.changed;  // a gun given back alone (TookAway) is no change of theirs
			out.redraw = Done(a_gear, step, a_now, a_inHand);
			a_gear.checkAt = a_now + CHECK_INTERVAL;
			return out;
		}
		if (a_gear.dressed && a_now >= a_gear.checkAt) {
			a_gear.checkAt = a_now + CHECK_INTERVAL;
			if (a_wears(a_gear.worn)) {
				a_gear.fixes = 0;
			} else if (a_gear.fixes < MAX_FIXES) {
				++a_gear.fixes;
				Redress(a_gear);
				out.refit = true;
			}
		}
		return out;
	}
}
