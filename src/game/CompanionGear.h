#pragma once

#include "game/GearPlan.h"

#include <algorithm>
#include <cstdint>
#include <vector>

// What our copy of a friend's companion is lent so it wears what the friend's companion wears. Kept free of the game so it
// can be tested.
//
// A companion's gear is what its player handed it: armor found in a vault, a gun built at a workbench. A mirrored NPC is
// dressed only from what it carries (GearPlan), or from what its own leveled lists can roll (RolledGear), and a
// companion is neither: a friend's companion is left out of RolledGear (its gear is no roll), and what the friend handed
// it was never in our copy's inventory. So their Piper wore her own coat and hat here, whatever they gave her.
//
// Now our copy is lent what the friend's companion wears and it lacks, built with the friend's mods, and puts away (takes
// off, keeps in its pockets) what it wears of its own that the friend's does not. It is all given back while our copy is
// still a mirror: whenever we stop mirroring it (NpcSync::StopMirroring), which is before every save and every load, at
// the session's end, when its cell unloads and when its runner changes. The lent items are taken out and what it put away
// is put on again, so no save of ours holds the friend's gear on it, and the companion is dressed as our game had it.
// A lent item the friend's companion stops wearing is given back at once. One gone from our copy (a pickpocket's take) is
// never lent again while the loan lasts.
namespace CompanionGear
{
	using GearPlan::Slots;

	// What we did to one copy, kept till it is given back.
	struct Loan
	{
		std::uint32_t              copy = 0;  // our copy's form ID: a loan for another copy of the same NPC is not this one's
		std::vector<std::uint32_t> lent;      // items we gave it, one each
		std::vector<std::uint32_t> putAway;   // items of its own we took off

		[[nodiscard]] bool Empty() const { return lent.empty() && putAway.empty(); }
	};

	// One pass gives back, lends and takes off. GearPlan's equips (Equipment::Wear) then put the owner's items on.
	struct Plan
	{
		std::vector<std::uint32_t> giveBack;  // lent items the owner's companion no longer wears: taken out
		std::vector<std::uint32_t> lend;      // what it wears that our copy lacks: given
		std::vector<std::uint32_t> putAway;   // what our copy wears of its own that the owner's does not: taken off

		[[nodiscard]] bool Changes() const { return !giveBack.empty() || !lend.empty() || !putAway.empty(); }
	};

	// What may be lent or put away: an item with a body slot or held in the hands. Never a grenade or mine (a copy holds the
	// one throwable it replays, Equipment::HoldThrowable) nor an item without slots (none of this game's, or no armor or gun).
	[[nodiscard]] constexpr bool Dressing(Slots a_slots)
	{
		return a_slots != 0 && (a_slots & GearPlan::THROWABLE_SLOT) == 0;
	}

	// The pass for our copy. a_worn is what it wears now, a_wanted what the friend's companion wears. a_has(item) says our copy
	// carries one, a_lendable(item) that it is an armor piece or a gun of this game and no power armor piece, a_known(item) that this
	// game has the item. a_slots(item) is GearPlan::Slots.
	// - Lent: what the friend's wears, is lendable and our copy carries none of, unless lent already. In a power armor frame
	//   only what goes in the hands (the frame's pieces are MirrorFrames').
	// - Put away: what it wears that the friend's does not, of its own (not lent). When an item the friend's wears is not in
	//   this game (a plugin we lack), only what is in the way of one that goes on: our copy is not stripped of what fills a
	//   slot the friend's fills with something we can't show.
	// - Given back: lent items the friend's no longer wears.
	template <class Has, class Lendable, class Known, class SlotsOf>
	Plan Make(const Loan& a_loan, const std::vector<std::uint32_t>& a_worn, const std::vector<std::uint32_t>& a_wanted, bool a_inFrame, Has a_has, Lendable a_lendable,
		Known a_known, SlotsOf a_slots)
	{
		Plan plan;
		for (const auto item : a_loan.lent) {
			if (!std::ranges::contains(a_wanted, item)) {
				plan.giveBack.push_back(item);
			}
		}
		bool  allKnown = true;
		Slots goingOn = 0;  // the slots of what the friend's wears that ours will wear
		for (const auto item : a_wanted) {
			if (!a_known(item)) {
				allKnown = false;
				continue;
			}
			const auto slots = a_slots(item);
			if (!Dressing(slots) || (a_inFrame && !GearPlan::InHands(slots))) {
				continue;
			}
			if (a_has(item) || std::ranges::contains(a_loan.lent, item)) {
				goingOn |= slots;
				continue;
			}
			if (a_lendable(item) && !std::ranges::contains(plan.lend, item)) {
				plan.lend.push_back(item);
				goingOn |= slots;
			}
		}
		for (const auto item : a_worn) {
			const auto slots = a_slots(item);
			if (std::ranges::contains(a_wanted, item) || std::ranges::contains(a_loan.lent, item) || std::ranges::contains(plan.putAway, item) || !Dressing(slots) ||
				(a_inFrame && !GearPlan::InHands(slots))) {
				continue;
			}
			if (allKnown || (slots & goingOn) != 0) {
				plan.putAway.push_back(item);
			}
		}
		return plan;
	}

	// What a pass did, written into the loan: the plan's gives back and take-offs, and a_lent, the items that went in (a give can fail).
	inline void Record(Loan& a_loan, const Plan& a_plan, const std::vector<std::uint32_t>& a_lent)
	{
		std::erase_if(a_loan.lent, [&](std::uint32_t a_item) { return std::ranges::contains(a_plan.giveBack, a_item); });
		for (const auto item : a_lent) {
			if (!std::ranges::contains(a_loan.lent, item)) {
				a_loan.lent.push_back(item);
			}
		}
		for (const auto item : a_plan.putAway) {
			if (!std::ranges::contains(a_loan.putAway, item)) {
				a_loan.putAway.push_back(item);
			}
		}
	}

	// The loan given back: every lent item out, and what it put away of its own that it still carries and doesn't wear put on
	// again, in the order it was taken off.
	struct Return
	{
		std::vector<std::uint32_t> takeOut;
		std::vector<std::uint32_t> putOn;
	};

	template <class Has>
	Return GiveBack(const Loan& a_loan, const std::vector<std::uint32_t>& a_worn, Has a_has)
	{
		Return back{ .takeOut = a_loan.lent };
		for (const auto item : a_loan.putAway) {
			if (a_has(item) && !std::ranges::contains(a_worn, item) && !std::ranges::contains(a_loan.lent, item)) {
				back.putOn.push_back(item);
			}
		}
		return back;
	}
}
