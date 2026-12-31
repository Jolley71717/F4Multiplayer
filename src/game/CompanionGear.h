#pragma once

#include "game/GearPlan.h"

#include <algorithm>
#include <cstdint>
#include <vector>

// What our copy of a friend's companion is lent so it wears what the friend's companion wears. Kept free of the game so it
// can be tested.
//
// Lent the same way: our copy of a settler the host's game made (Spawns::IsSettlerCopy: a beacon's recruit). Its clothes are
// what the host's game rolled for it and what the host gave it since, and ours rolled its own: a suit the host put on one never
// showed here (GitHub #1291). The host's own settlers are never copies there, so nothing is lent onto them. A settler with a
// place in the game's data (Sturges) is each game's own, as before.
//
// A companion's gear is what its player handed it: armor found in a vault, a gun built at a workbench. A mirrored NPC is
// dressed only from what it carries (GearPlan), or from what its own leveled lists can roll (RolledGear), and a
// companion is neither: a friend's companion is left out of RolledGear (its gear is no roll), and what the friend handed
// it was never in our copy's inventory. So their Piper wore her own coat and hat here, whatever they gave her.
//
// Now our copy is lent what the friend's companion wears and it lacks, built with the friend's mods, and puts away (takes
// off, keeps in its pockets) what it wears of its own that the friend's does not. It is all given back while our copy is
// still a mirror: whenever we stop mirroring it (NpcSync::StopMirroring), which is before every save and every load, at
// the session's end, when its cell unloads and when its runner changes, and as soon as it is a friend's companion no
// longer or dies (NpcSync::CheckLoans). The lent items are taken out and what it put away is put on again, so no save of
// ours holds the friend's gear on it, and the companion is dressed as our game had it.
// A lent item the friend's companion stops wearing is given back at once. One gone from our copy (a pickpocket's take) is
// never lent again in the session, through every give-back and lend after: a take and a save would otherwise bring a fresh
// one to take again.
// Only a whole report (NpcEquipment::rolledRead: everything it wears said, each item known here) gives back or strips. A
// report that is not whole (over the wire's bounds, an item with no ID here, an inventory its game hasn't filled yet) only
// lends what it names and puts away what is in that item's way.
namespace CompanionGear
{
	using GearPlan::Slots;

	// What an NPC we mirror is to this game, for Lends.
	struct Who
	{
		bool friendsCompanion = false;  // it follows a friend
		bool hostsSettler = false;      // our copy of a settler the host's game made
		bool ourCompanion = false;      // it follows our player: its gear is what they gave it
		bool dead = false;              // a corpse holds no more than its own
	};

	// Whether our copy is lent what its owner's wears. Once no, a loan is given back.
	[[nodiscard]] constexpr bool Lends(const Who& a_who)
	{
		return (a_who.friendsCompanion || a_who.hostsSettler) && !a_who.ourCompanion && !a_who.dead;
	}

	// Whether a loan is given back as we stop mirroring. Not that of a settler's copy only because our game runs it from now on
	// (or nobody's does for a moment): it stands here as before, and would change clothes before our player's eyes, and tell the
	// others so. Any other stop (a save, a load, its cell gone, the session's end) gives it back.
	[[nodiscard]] constexpr bool GivesBackAtStop(bool a_hostsSettler, bool a_runnerChanged)
	{
		return !(a_hostsSettler && a_runnerChanged);
	}

	// What we did to one copy, kept till it is given back. taken outlives the give-back, for the session.
	struct Loan
	{
		std::uint32_t              copy = 0;  // our copy's form ID: a loan for another copy of the same NPC is not this one's
		std::vector<std::uint32_t> lent;      // items we gave it, one each
		std::vector<std::uint32_t> putAway;   // items of its own we took off
		std::vector<std::uint32_t> putOn;     // items of its own we put on, which it did not wear: not put on again at the give-back
		std::vector<std::uint32_t> taken;     // lent items gone from our copy that we didn't take out: never lent again

		// Nothing of ours on it and nothing of its own off: a give-back has nothing to do.
		[[nodiscard]] bool Empty() const { return lent.empty() && putAway.empty(); }
	};

	// One pass, in one item work (Equipment::LendCompanionGear): gives back, lends, takes off what is in the way and can be
	// replaced (ToTakeOff), then puts the owner's items on (GearPlan::Equip).
	struct Plan
	{
		std::vector<std::uint32_t> giveBack;  // lent items the owner's companion no longer wears: taken out
		std::vector<std::uint32_t> lend;      // what it wears that our copy lacks: given
		std::vector<std::uint32_t> putAway;   // what our copy wears of its own that the owner's does not: taken off
		std::vector<std::uint32_t> lost;      // lent items our copy holds no more (taken from it): written off, never lent again

		[[nodiscard]] bool Changes() const { return !giveBack.empty() || !lend.empty() || !putAway.empty(); }
	};

	// What may be lent or put away: an item with a body slot or held in the hands. Never a grenade or mine (a copy holds the
	// one throwable it replays, Equipment::HoldThrowable) nor an item without slots (none of this game's, or no armor or gun).
	[[nodiscard]] constexpr bool Dressing(Slots a_slots)
	{
		return a_slots != 0 && (a_slots & GearPlan::THROWABLE_SLOT) == 0;
	}

	// The pass for our copy. a_worn is what it wears now, a_wanted what the friend's companion wears, a_whole that the report
	// says all of it (rolledRead). a_has(item) says our copy carries one, a_lendable(item) that it is an armor piece or a gun
	// of this game and no power armor piece, a_known(item) that this game has the item. a_slots(item) is GearPlan::Slots.
	// - Lost: lent items our copy carries no more. They are written off and are never lent again (Loan::taken).
	// - Lent: what the friend's wears, is lendable and our copy carries none of, unless lent already or taken. In a power armor
	//   frame only what goes in the hands (the frame's pieces are MirrorFrames').
	//   One taken from it is not shown again, and counts as an item this game lacks for what is put away. So does one that is
	//   not lendable (a power armor piece the friend's wears outside a frame).
	// - Put away: what it wears that the friend's does not, of its own (not lent). When an item the friend's wears is not in
	//   this game (a plugin we lack), or the report is not whole, only what is in the way of one that goes on: our copy is not
	//   stripped of what fills a slot the friend's fills with something we can't show or weren't told.
	// - Given back: lent items the friend's no longer wears, from a whole report only.
	template <class Has, class Lendable, class Known, class SlotsOf>
	Plan Make(const Loan& a_loan, const std::vector<std::uint32_t>& a_worn, const std::vector<std::uint32_t>& a_wanted, bool a_whole, bool a_inFrame, Has a_has,
		Lendable a_lendable, Known a_known, SlotsOf a_slots)
	{
		Plan plan;
		for (const auto item : a_loan.lent) {
			if (!a_has(item)) {
				plan.lost.push_back(item);
			} else if (a_whole && !std::ranges::contains(a_wanted, item)) {
				plan.giveBack.push_back(item);
			}
		}
		const auto onLoan = [&](std::uint32_t a_item) { return std::ranges::contains(a_loan.lent, a_item) && !std::ranges::contains(plan.lost, a_item); };
		bool       allKnown = a_whole;
		Slots      goingOn = 0;  // the slots of what the friend's wears that ours will wear
		for (const auto item : a_wanted) {
			if (!a_known(item)) {
				allKnown = false;
				continue;
			}
			const auto slots = a_slots(item);
			if (!Dressing(slots) || (a_inFrame && !GearPlan::InHands(slots))) {
				continue;
			}
			if (a_has(item) || onLoan(item)) {
				goingOn |= slots;
				continue;
			}
			if (std::ranges::contains(a_loan.taken, item) || std::ranges::contains(plan.lost, item)) {
				allKnown = false;  // taken from her, so shown no more, like one this game lacks
				continue;
			}
			if (!a_lendable(item)) {
				allKnown = false;  // never lent here (a power armor piece outside a frame), so shown no more either
				continue;
			}
			if (!std::ranges::contains(plan.lend, item)) {
				plan.lend.push_back(item);
			}
			goingOn |= slots;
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

	// What of the plan's put-aways to take off now, after the lend and before the owner's items go on (GearPlan::Equip puts
	// nothing over a piece of its own, so what is in the way comes off first). Never one in the slots of an item the owner's
	// wears that our copy doesn't hold after the lend (a give that failed, one taken from her): her own pieces stay on until
	// what goes on in their place can. a_has(item) says our copy carries one now.
	template <class Has, class SlotsOf>
	std::vector<std::uint32_t> ToTakeOff(const Plan& a_plan, const std::vector<std::uint32_t>& a_wanted, bool a_inFrame, Has a_has, SlotsOf a_slots)
	{
		Slots missing = 0;  // what the owner's fills that ours can't yet
		for (const auto item : a_wanted) {
			const auto slots = a_slots(item);
			if (Dressing(slots) && !(a_inFrame && !GearPlan::InHands(slots)) && !a_has(item)) {
				missing |= slots;
			}
		}
		std::vector<std::uint32_t> out;
		for (const auto item : a_plan.putAway) {
			if ((a_slots(item) & missing) == 0) {
				out.push_back(item);
			}
		}
		return out;
	}



	// What a pass did, written into the loan: the plan's gives back, losses and take-offs, and a_lent, the items that went in
	// (a give can fail).
	inline void Record(Loan& a_loan, const Plan& a_plan, const std::vector<std::uint32_t>& a_lent)
	{
		std::erase_if(a_loan.lent, [&](std::uint32_t a_item) { return std::ranges::contains(a_plan.giveBack, a_item) || std::ranges::contains(a_plan.lost, a_item); });
		for (const auto item : a_plan.lost) {
			if (!std::ranges::contains(a_loan.taken, item)) {
				a_loan.taken.push_back(item);
			}
		}
		for (const auto item : a_lent) {
			if (!std::ranges::contains(a_loan.lent, item)) {
				a_loan.lent.push_back(item);
			}
		}
		// Codsworth changes his weapon in a fight every few seconds, each time with a report: the one he had on here is put away,
		// and the one we put on for a moment is not his to get back (a give-back put that on over his own).
		for (const auto item : a_plan.putAway) {
			if (!std::ranges::contains(a_loan.putAway, item) && !std::ranges::contains(a_loan.putOn, item)) {
				a_loan.putAway.push_back(item);
			}
		}
	}

	// What the pass put on afterwards (GearPlan::Equip), noted when it is the copy's own and was not on as the loan began.
	inline void RecordPutOn(Loan& a_loan, const std::vector<std::uint32_t>& a_equipped)
	{
		for (const auto item : a_equipped) {
			if (!std::ranges::contains(a_loan.lent, item) && !std::ranges::contains(a_loan.putAway, item) && !std::ranges::contains(a_loan.putOn, item)) {
				a_loan.putOn.push_back(item);
			}
		}
	}

	// Whether a pass is worth a line in the log: something of the owner's came, went or was taken, or a piece of the copy's own is
	// put away for the first time. Its own two weapons changed for one another is not (95 lines in a player's 4 hours).
	[[nodiscard]] inline bool Tells(const Plan& a_plan, std::size_t a_putAwayBefore, std::size_t a_putAwayNow)
	{
		return !a_plan.giveBack.empty() || !a_plan.lend.empty() || !a_plan.lost.empty() || a_putAwayNow > a_putAwayBefore;
	}

	// The loan given back: every lent item it still holds out, and what it put away of its own that it still carries and
	// doesn't wear put on again, in the order it was taken off. taken: the lent items it holds no more.
	struct Return
	{
		std::vector<std::uint32_t> takeOut;
		std::vector<std::uint32_t> putOn;
		std::vector<std::uint32_t> taken;
	};

	template <class Has>
	Return GiveBack(const Loan& a_loan, const std::vector<std::uint32_t>& a_worn, Has a_has)
	{
		Return back;
		for (const auto item : a_loan.lent) {
			(a_has(item) ? back.takeOut : back.taken).push_back(item);
		}
		for (const auto item : a_loan.putAway) {
			if (a_has(item) && !std::ranges::contains(a_worn, item) && !std::ranges::contains(a_loan.lent, item)) {
				back.putOn.push_back(item);
			}
		}
		return back;
	}

	// The loan once given back: nothing lent or put away, and what was taken from it remembered (Loan::taken).
	inline void Returned(Loan& a_loan, const Return& a_back)
	{
		a_loan.lent.clear();
		a_loan.putAway.clear();
		a_loan.putOn.clear();
		for (const auto item : a_back.taken) {
			if (!std::ranges::contains(a_loan.taken, item)) {
				a_loan.taken.push_back(item);
			}
		}
	}

	// A loan that ended, given back or with nothing to give back (Empty: only putOn is left of it): only what was taken from it is
	// remembered. putOn kept into the next loan would take an item of its own that it wears by then for one we put on, and leave
	// it off at that one's give-back. False when nothing was taken, so there is nothing to keep.
	[[nodiscard]] inline bool KeepsTaken(Loan& a_loan)
	{
		a_loan.lent.clear();
		a_loan.putAway.clear();
		a_loan.putOn.clear();
		return !a_loan.taken.empty();
	}
}
