#pragma once

#include "Protocol.h"
#include "game/GearClass.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A friend borrows a power armor frame our game made (one we found or looted, parked where they can reach it), or we
// borrow one of theirs: the rules, kept free of the game so they can be tested (FrameLoans plays them).
// The frame stays the owner's: it is a spawn their game runs (Spawns, FrameShare::SharesMade), and the loan is live
// session state the server keeps beside its spawns, never saved (Server.cpp). The owner's game reads the kit (its
// pieces and its fusion core) off the frame and sends it; the borrower's game puts copies of it into its copy of the
// frame, each named as the owner's ("Sam's T-60 Left Arm") so it never stacks with the borrower's own and can be found
// again. The borrower gets in and out through the engine's own activation. As they get out, every named item is
// gathered from the copy and from the borrower (one whose name was lost, by its base from the copy: TakeUnnamed), its
// condition read and the item removed, and the copy goes back to being the spawn's: the owner's game moves its frame
// to where they left it and wears its pieces down to what came back. A return can only lower a condition, and never
// takes anything of the owner's (AfterReturn).
namespace FrameLoan
{
	using Clock = std::chrono::steady_clock;

	// ---- The borrower's press -------------------------------------------------------------------------------

	enum class Press
	{
		kEnter,       // lent to us and filled: the engine gets our player in
		kAsk,         // ask its owner (kBorrowFrame)
		kWait,        // asked already, or lent and the kit not in yet: told so again
		kNotLending,  // its owner lends no frames (bLendPowerArmor off)
		kLent,        // lent to someone else now
		kOwnerGone,   // its owner is not in the session
		kBusy,        // we have asked for or borrowed another frame
	};

	struct PressFacts
	{
		bool ownerHere = false;    // its owner's status is in
		bool ownerLends = false;   // and says they lend
		bool ours = false;         // lent to us (kFrameLent named us)
		bool filled = false;       // our copy holds the kit
		bool asked = false;        // our ask for it is out, not answered and not timed out
		bool otherLoan = false;    // an ask or a loan of ours for another frame
		bool lentToOther = false;  // kFrameLent named someone else
	};

	constexpr Press ChoosePress(const PressFacts& a_facts)
	{
		if (a_facts.ours) {
			return a_facts.filled ? Press::kEnter : Press::kWait;
		}
		if (a_facts.asked) {
			return Press::kWait;
		}
		if (!a_facts.ownerHere) {
			return Press::kOwnerGone;
		}
		if (a_facts.lentToOther) {
			return Press::kLent;
		}
		if (!a_facts.ownerLends) {
			return Press::kNotLending;
		}
		if (a_facts.otherLoan) {
			return Press::kBusy;
		}
		return Press::kAsk;
	}

	// An ask the owner's game never answered (it was loading, say) is given up after this: the next press asks again.
	constexpr auto ASK_TIMEOUT = std::chrono::seconds(10);
	// A frame lent to us that our player never got into is given back after this, the kit taken out of it again.
	constexpr auto ENTER_TIMEOUT = std::chrono::seconds(60);
	// Out of it this long (not back in): the loan is over. The engine moves a frame to where its wearer stands as they
	// get out, and builds its 3D again, over a second or so.
	constexpr auto EXIT_SETTLE = std::chrono::seconds(2);

	// ---- The borrower's loan as it goes ---------------------------------------------------------------------

	enum class Stage
	{
		kNone,
		kAsked,  // kBorrowFrame sent
		kLent,   // kFrameLent named us: the kit is in our copy, our player not in it yet
		kWorn,   // our player is in it
		kOut,    // our player got out of it, EXIT_SETTLE not over yet
	};

	struct WearFacts
	{
		bool copyThere = false;  // our copy of the frame still exists
		bool in = false;         // our player is in our copy (seated in it, or wearing it)
		bool inArmor = false;    // our player is in power armor at all (Equipment::InPowerArmor)
	};

	enum class Step
	{
		kNone,
		kGiveUp,  // the ask timed out: forgotten
		kWorn,    // our player got in (or back in)
		kOut,     // our player got out: the settle starts
		kReturn,  // the loan is over: the kit gathered and the frame given back (or gone, ownerless)
	};

	// What the loan does next, from its stage (since a_since) and what our game shows of it. Our player in power armor
	// while our copy does not resolve (a cell changing under them) is taken as still in it: never out on that, nor given
	// back. Given back only after the settle, and only once they are out of power armor altogether (never gathered from
	// while a frame is on them).
	constexpr Step NextStep(Stage a_stage, Clock::duration a_since, const WearFacts& a_facts)
	{
		const bool unsure = a_facts.inArmor && !a_facts.copyThere;
		switch (a_stage) {
		case Stage::kAsked:
			return a_since >= ASK_TIMEOUT ? Step::kGiveUp : Step::kNone;
		case Stage::kLent:
			if (a_facts.in) {
				return Step::kWorn;
			}
			if (unsure) {
				return Step::kNone;
			}
			return !a_facts.copyThere || a_since >= ENTER_TIMEOUT ? Step::kReturn : Step::kNone;
		case Stage::kWorn:
			return a_facts.in || unsure ? Step::kNone : Step::kOut;
		case Stage::kOut:
			if (a_facts.in) {
				return Step::kWorn;
			}
			if (a_facts.inArmor) {
				return Step::kNone;  // in power armor again (ours, unseen, or another frame): given back once out of it
			}
			return a_since >= EXIT_SETTLE ? Step::kReturn : Step::kNone;
		case Stage::kNone:
			break;
		}
		return Step::kNone;
	}

	// ---- A worn loan's end with its owner still in the session ---------------------------------------------------

	// A loan worn on past its end ("ownerless": the server ended it, or our session did) is meant for an owner who is
	// gone: their spawn went with them, and nothing else of the frame is left to show. With them in the session it is not
	// so: their game let the frame go (a load, or their player got into it as a late grant went out), or the link that
	// failed was ours, or theirs and they are back. Their frame stands again in their game and a copy of it in every other,
	// ours too, and they may use it or lend it again, while our player wears on a copy of it beside it: the frame shown
	// twice, and two players in one frame. So our player is sent out of it (Actor.SwitchToPowerArmor with None, as after
	// a load of a save made in it), again every SEND_OUT_EVERY while they are still in it, and the suit and the copies of
	// the kit go as they get out, with no return (the owner keeps every original). The model: specs/tla/FrameLoan.tla,
	// fix "sendout".
	struct OwnerlessFacts
	{
		Stage stage = Stage::kNone;
		bool  ownerless = false;  // the loan ended under our player
		bool  ownerHere = false;  // its owner is in the session we are in (none while we are in none)
		bool  in = false;         // our player is in our copy
	};

	constexpr auto SEND_OUT_EVERY = std::chrono::seconds(3);

	// Whether our player is sent out of the ownerless suit now: a_sinceSent is the time since the last send-out (none
	// before the first).
	constexpr bool SendsOut(const OwnerlessFacts& a_facts, std::optional<Clock::duration> a_sinceSent)
	{
		if (a_facts.stage != Stage::kWorn || !a_facts.ownerless || !a_facts.ownerHere || !a_facts.in) {
			return false;
		}
		return !a_sinceSent || *a_sinceSent >= SEND_OUT_EVERY;
	}

	// Whether our player is told that its owner left as the server ends a loan they wear (kFrameReturned, ended): only
	// when they did. The server tells everyone a player left (kPlayerLeft) before it ends their loans, so an owner still
	// in the session as the end comes did not leave: their game let the frame go. Then our player is sent out of it
	// (SendsOut) and told the loan is over as they are. An end by our own session's end says nothing (FrameLoans::Reset):
	// the session's own notice does, and its owner is most likely still there (a short link failure, and the rejoin that
	// follows).
	constexpr bool SaysOwnerLeft(bool a_ownerHere)
	{
		return !a_ownerHere;
	}

	// After a load of a save made in a borrowed frame, the clean-up gathers from the copy and buries it once our player
	// has been out of it for EXIT_SETTLE (a_sinceOut; none while they are in it or in another frame): the engine's exit
	// runs on after the frame reads as empty (re-enabled, its 3D rebuilt, the player's own pieces moved back into it).
	// With no copy there is nothing to settle.
	constexpr bool CleanupDue(bool a_copy, std::optional<Clock::duration> a_sinceOut)
	{
		return !a_copy || (a_sinceOut && *a_sinceOut >= EXIT_SETTLE);
	}

	// The engine gets nobody out of power armor with no room where the frame is left and they step back to: E does
	// nothing, and neither does Actor.SwitchToPowerArmor with None, the clean-up's send-out. The rig's batch 14 had our
	// player stuck so after three loads of three, each with our copy of the owner's frame placed again some 25 units from
	// them as the load ended (the loan over, the owner's game shows its frame again where it stood, which is where our
	// player got in, and they had not walked off); every load they got out of had it 48 units away or more. So while the
	// clean-up waits for them to be out (a_waiting), no copy of a friend's frame stands within EXIT_CLEARANCE of them
	// (a_distance: NaN in another place): none is placed there, and one placed there goes (Spawns), until they are out.
	constexpr float EXIT_CLEARANCE = 256.0f;
	constexpr bool  KeepsClear(bool a_waiting, float a_distance)
	{
		return a_waiting && a_distance >= 0.0f && a_distance <= EXIT_CLEARANCE;
	}

	// Sent out for this long since the first send-out (a_sinceFirst; none before it) and still in: something else holds
	// them in (a wall at their back, a frame of someone else's), and the lent items they wear are taken off them there and
	// then, once (a_taken: done already), so that no borrower goes on in them, the owner's pieces, for as long as they stay
	// in. What is left in the frame (its core: the frame our player is in is never changed) goes as they get out. A load
	// that got out on the rig was out within 5 s of the first send-out.
	constexpr auto SEND_OUT_LIMIT = std::chrono::seconds(20);
	constexpr bool TakesWornBack(std::optional<Clock::duration> a_sinceFirst, bool a_taken)
	{
		return !a_taken && a_sinceFirst && *a_sinceFirst >= SEND_OUT_LIMIT;
	}

	// The last resort. Sent out for SEND_OUT_LIMIT and still in (a 3-player session on 0.29.10: eight send-outs over 21 s,
	// then a real hold of E, did nothing, and the player stayed in the suit until a load), our player is taken out by the
	// steps of the engine's own exit, run to their end at once, as a friend's NPC is taken out of a frame copy
	// (Equipment::ForceOutOfPowerArmor: no exit animation, set down where they stand). Every FORCE_EVERY, at most MAX_FORCES
	// times. The send-outs stop as the first is due (SendsAgain), so no forced run lands on an exit a send-out just began,
	// and none keeps the power armor state from settling.
	// Never while anything else has the player: the vanilla exit refuses there, and the 20 s run out, most likely on a
	// vertibird ride in a suit (the vertibird's seat is their furniture then); forced there, the begin puts the frame at
	// them in the air and the finish sets them down out of the suit while still in the seat. So it waits while they sit
	// in other furniture than the frame (a_facts.otherSeat; the game has no mount for the player, a vertibird is
	// furniture), are off the ground (jumping, falling, flying, swimming, climbing), a menu is up (any of OpenMenus', a
	// loading screen too: dialogue, VATS, a terminal, a lock, the wait and sleep menus, a message box and the inventory
	// ones), or the engine's power armor state changed within STATE_STEADY (an exit going on by itself: never run over).
	// A try put off so is no try (MAX_FORCES).
	// Still in after MAX_FORCES runs, or TELL_STUCK_AFTER since the first send-out however many runs there were (a state
	// that never settles), they are told so, once, as soon as nothing else has them (the send-out of a loan ended: to save
	// and load, and the clean-up after that load sends them out; the clean-up after a load: to load a save made before they
	// borrowed it, as loading that one again comes back round here). Both the send-out of a worn loan ended with its owner
	// here and the clean-up after a load.
	constexpr auto          FORCE_EVERY = std::chrono::seconds(5);
	constexpr std::uint32_t MAX_FORCES = 3;
	constexpr auto          STATE_STEADY = std::chrono::seconds(3);
	constexpr auto          TELL_STUCK_AFTER = std::chrono::seconds(60);

	// Whether our player, still in, is sent out (again): only until the forced exit is due (SEND_OUT_LIMIT after the first
	// send-out, a_sinceFirst; none before it).
	constexpr bool SendsAgain(std::optional<Clock::duration> a_sinceFirst)
	{
		return !a_sinceFirst || *a_sinceFirst < SEND_OUT_LIMIT;
	}

	enum class Force
	{
		kNone,
		kForce,      // the engine's exit, run to its end now
		kTellStuck,  // nothing got them out: they are told what to do
	};

	struct ForceFacts
	{
		std::optional<Clock::duration> sinceFirst;   // since the first send-out; none: never sent out
		std::uint32_t                  forced = 0;   // runs so far
		std::optional<Clock::duration> sinceForced;  // since the last run; none before the first
		bool                           told = false;
		bool                           otherSeat = false;  // in furniture other than the frame (a vertibird's seat)
		bool                           offGround = false;
		bool                           menu = false;
		Clock::duration                steady{};  // the power armor state unchanged this long
	};

	// Nothing else has the player now (ForceFacts' otherSeat, offGround, menu): the forced exit, or the word, may go.
	constexpr bool ClearToForce(const ForceFacts& a_facts)
	{
		return !a_facts.otherSeat && !a_facts.offGround && !a_facts.menu;
	}

	constexpr Force ForcesOut(const ForceFacts& a_facts)
	{
		if (!a_facts.sinceFirst || *a_facts.sinceFirst < SEND_OUT_LIMIT) {
			return Force::kNone;
		}
		if (a_facts.sinceForced && *a_facts.sinceForced < FORCE_EVERY) {
			return Force::kNone;
		}
		if (!ClearToForce(a_facts)) {
			return Force::kNone;
		}
		if (a_facts.forced < MAX_FORCES && a_facts.steady >= STATE_STEADY) {
			return Force::kForce;
		}
		// The word has its own deadline: a state that never settles never runs the exit, and must not keep it back.
		if (!a_facts.told && (a_facts.forced >= MAX_FORCES || *a_facts.sinceFirst >= TELL_STUCK_AFTER)) {
			return Force::kTellStuck;
		}
		return Force::kNone;
	}

	// Whether the spawn a_id is the one lent to us (a_ours, with a_stage): from the kit coming until the loan ends. Spawn id 0
	// is none, so a loan worn on past its session (which lets go of its id) holds no spawn of the next session.
	constexpr bool HoldsSpawn(Stage a_stage, std::uint32_t a_ours, std::uint32_t a_id)
	{
		return a_id != 0 && a_id == a_ours && a_stage != Stage::kNone && a_stage != Stage::kAsked;
	}

	// Whether our status tells the frame we got out of last as our parked one. Not a frame of ours lent out (it stands hidden
	// here), nor the copy lent to us (a_borrowedCopy): it is its owner's spawn, which their game and every other already
	// place and move, and a parked copy of it told as ours would stand beside it for the EXIT_SETTLE after we get out.
	constexpr bool TellsParked(bool a_lentOut, bool a_borrowedCopy)
	{
		return !a_lentOut && !a_borrowedCopy;
	}

	// One lent item as the borrower's game named it: what to gather at the return.
	struct Tag
	{
		std::uint8_t  slot = 0;
		std::uint32_t base = 0;
		std::string   name;  // the name our copy of it was given ("Sam's T-60 Left Arm")
		bool          core = false;

		bool operator==(const Tag&) const = default;
	};

	// Whether an item found in our copy or on our player is that lent item: of its base, and named as it was named.
	inline bool IsTagged(const Tag& a_tag, std::uint32_t a_base, std::string_view a_name)
	{
		return a_base == a_tag.base && !a_tag.name.empty() && a_name == a_tag.name;
	}

	// A condition as the wire carries it: 0..1, or -1 for none.
	inline float Health(float a_health)
	{
		return std::isfinite(a_health) && a_health >= 0.0f ? (std::min)(a_health, 1.0f) : -1.0f;
	}

	// One lent item found as the loan ends, with its condition then.
	struct Found
	{
		std::uint8_t slot = 0;
		float        health = -1.0f;
	};

	// The return's word on each lent item our copies were made of, in slot order: found, with its condition (the lowest,
	// should one be found twice), or not found: our game could not find it (dropped, sold, stored, a core used up, or a
	// copy that lost its name), and the owner keeps theirs as it is (AfterReturn). With our copy gone (a_copyGone:
	// unloaded with its cell, what was in it with it) one not found is left out: it went with the copy.
	inline std::vector<Protocol::ReturnedItem> ComposeReturn(const std::vector<Tag>& a_tags, const std::vector<Found>& a_found, bool a_copyGone = false)
	{
		std::vector<Protocol::ReturnedItem> out;
		for (const auto& tag : a_tags) {
			if (std::ranges::any_of(out, [&](const Protocol::ReturnedItem& a_item) { return a_item.slot == tag.slot; }) || tag.slot >= Protocol::MAX_LENT_ITEMS) {
				continue;
			}
			Protocol::ReturnedItem item{ .slot = tag.slot, .found = false, .health = -1.0f };
			for (const auto& found : a_found) {
				if (found.slot != tag.slot) {
					continue;
				}
				const float health = Health(found.health);
				if (!item.found) {
					item.found = true;
					item.health = health;
				} else if (health >= 0.0f && (item.health < 0.0f || health < item.health)) {
					item.health = health;
				}
			}
			if (!item.found && a_copyGone) {
				continue;
			}
			out.push_back(item);
		}
		std::ranges::sort(out, {}, &Protocol::ReturnedItem::slot);
		if (out.size() > Protocol::MAX_LENT_ITEMS) {
			out.resize(Protocol::MAX_LENT_ITEMS);
		}
		return out;
	}

	// ---- Pieces forfeited -----------------------------------------------------------------------------------

	// A loan worn and then ended leaves its owner every original: a return never takes one out (AfterReturn), and a loan
	// that ends without one (its owner left or loaded a save, their game let the frame go, the session ended, or we loaded
	// a save made in the frame) says nothing at all. A lent copy our player had put somewhere by then (a chest, a
	// workbench, a vendor, the floor), on neither them nor the copy as the lent items were gathered (by name, or from the
	// copy by base and mods: TakeUnnamed, FitsUnnamed), would be the piece twice. Its tag is forfeit: Drops and Gifts refuse
	// it as any lent copy, and one our player has on them again (taken back out of the chest, bought back) is removed: one
	// item for each forfeit, which is then spent (a name is not one loan's alone: the same frame lent again names its copies
	// the same, so two copies left behind are two forfeits). Kept with the save (the LOAN record), at most MAX_FORFEITS, the
	// oldest dropped.
	constexpr std::size_t MAX_FORFEITS = 64;

	// The tags of a_tags of which no item was found (by slot).
	inline std::vector<Tag> NotFound(const std::vector<Tag>& a_tags, const std::vector<Found>& a_found)
	{
		std::vector<Tag> out;
		for (const auto& tag : a_tags) {
			if (std::ranges::none_of(a_found, [&](const Found& a_item) { return a_item.slot == tag.slot; })) {
				out.push_back(tag);
			}
		}
		return out;
	}

	// a_tags put on a_list, one forfeit each (beside one of the same name already on it: each stands for one item left
	// behind), the newest last. One with no name is left out (no item is ever tagged so), and past a_max the oldest go.
	inline void Forfeit(std::vector<Tag>& a_list, const std::vector<Tag>& a_tags, std::size_t a_max = MAX_FORFEITS)
	{
		for (const auto& tag : a_tags) {
			if (!tag.name.empty()) {
				a_list.push_back(tag);
			}
		}
		if (a_list.size() > a_max) {
			a_list.erase(a_list.begin(), a_list.begin() + static_cast<std::ptrdiff_t>(a_list.size() - a_max));
		}
	}

	// Only a lent item our game saw while our player was in the frame (by its name, in our copy or on our player: the
	// engine moves the pieces from the frame onto its wearer as they get in) can be forfeit. One never seen then was never
	// in our world to be put anywhere: the kit lost from our copy before they got in (the rig's batch 12, every lent item
	// gone from the copy within 0.3 s of the lend) left all six not found at every return, and each worn loan forfeited
	// six names that nothing here held, filling the list and making Drops and Gifts refuse them. a_held: the slots seen.

	// The slots of a_seen that name a lent item of a_tags, added to a_held once each.
	inline void Hold(std::vector<std::uint8_t>& a_held, const std::vector<Tag>& a_tags, const std::vector<std::uint8_t>& a_seen)
	{
		for (const auto slot : a_seen) {
			const bool lent = std::ranges::any_of(a_tags, [&](const Tag& a_tag) { return a_tag.slot == slot; });
			if (lent && std::ranges::find(a_held, slot) == a_held.end()) {
				a_held.push_back(slot);
			}
		}
	}

	// The tags of a_tags seen while worn (a_held), in a_tags' order: what a save made in the frame notes (the LOAN record),
	// so that a load forfeits no more than the loan's end would have.
	inline std::vector<Tag> Held(const std::vector<Tag>& a_tags, const std::vector<std::uint8_t>& a_held)
	{
		std::vector<Tag> out;
		for (const auto& tag : a_tags) {
			if (std::ranges::find(a_held, tag.slot) != a_held.end()) {
				out.push_back(tag);
			}
		}
		return out;
	}

	// The lent items forfeit as a worn loan ends: seen while worn (a_held), and not found now (a_found).
	inline std::vector<Tag> Forfeits(const std::vector<Tag>& a_tags, const std::vector<Found>& a_found, const std::vector<std::uint8_t>& a_held)
	{
		return NotFound(Held(a_tags, a_held), a_found);
	}

	// The lent items are looked for as our player gets in, and just before a save made in the frame (a_force: its record
	// notes them, and the load forfeits whatever of them it does not find), then every CONFIRM_EVERY while some are not
	// seen yet, but only for CONFIRM_FOR after they got in (a_sinceIn): the engine moves the pieces onto them within a
	// moment, and one not seen by then was not in our world (the kit gone before they got in), so a worn loan is not looked
	// through four times a second for hours. a_sinceLook: since the last look.
	constexpr auto CONFIRM_EVERY = std::chrono::milliseconds(250);
	constexpr auto CONFIRM_FOR = std::chrono::seconds(10);
	constexpr bool LooksForHeld(std::size_t a_held, std::size_t a_tags, bool a_force, Clock::duration a_sinceIn, Clock::duration a_sinceLook)
	{
		if (a_held >= a_tags) {
			return false;
		}
		return a_force || (a_sinceIn < CONFIRM_FOR && a_sinceLook >= CONFIRM_EVERY);
	}

	// What stays in our copy once the kit is in it (OnFrameLent): each lent item's copy, by its name. Anything else goes: a
	// list the engine made only as the first copy went in is filled from the frame's base container, pieces and a core from
	// nowhere, which the return would give our player as their own (GiveOwn) were they of a lent item's base. While some
	// lent item is not found by its name (a_allNamed false), every stack of a lent item's base stays: that may be it, and
	// the return takes it by its base and mods.
	inline bool KeepsAfterLend(const std::vector<Tag>& a_tags, std::uint32_t a_base, std::string_view a_name, bool a_allNamed)
	{
		return std::ranges::any_of(a_tags, [&](const Tag& a_tag) { return a_allNamed ? IsTagged(a_tag, a_base, a_name) : a_tag.base == a_base; });
	}

	// How many lent items of one base, not found by their names (a_unfound), are taken from our copy all the same, as items
	// of that base it still holds (a_inCopy). The copy was emptied before the kit went in, and nothing gets into it but off
	// our player: their own pieces, which may stand in for a lent one of the same base, and any of their own fusion cores
	// the entry moved into it (a_reserved: what GiveRest goes on to give back, CoresMoved), never taken. A copy left
	// behind would be a second of the owner's item, which they keep (AfterReturn).
	constexpr std::int32_t TakeUnnamed(std::int32_t a_unfound, std::int32_t a_inCopy, std::int32_t a_reserved)
	{
		return (std::max)(0, (std::min)(a_unfound, a_inCopy - (std::max)(a_reserved, 0)));
	}

	// Whether a stack in our copy may be taken as a lent item not found by its name (TakeUnnamed): its instance mods (ids,
	// any order) are the ones our copy of that item was made with. A piece of our player's own of that base, put on the frame
	// from the Pip-Boy in place of the lent one (now on our player), stays theirs unless it is the same piece in all but its
	// name and condition. a_made: none when not known (after a load: the co-save keeps no mods), and then any stack fits.
	inline bool FitsUnnamed(const std::optional<std::vector<std::uint32_t>>& a_made, std::vector<std::uint32_t> a_stack)
	{
		if (!a_made) {
			return true;
		}
		auto made = *a_made;
		std::ranges::sort(made);
		std::ranges::sort(a_stack);
		return made == a_stack;
	}

	// ---- The owner's side -----------------------------------------------------------------------------------

	struct LendFacts
	{
		bool lends = false;     // bLendPowerArmor
		bool here = false;      // the spawn is a frame of ours, here (our game runs it)
		bool inUse = false;     // someone here is in it (our player among them)
		bool lentOut = false;   // lent to someone already
	};

	// The answer to a friend's ask (kLoanAsked): kNone lends it.
	constexpr Protocol::LoanRefusal ChooseLend(const LendFacts& a_facts)
	{
		if (!a_facts.lends) {
			return Protocol::LoanRefusal::kNotLending;
		}
		if (!a_facts.here || a_facts.inUse) {
			return Protocol::LoanRefusal::kUnavailable;
		}
		if (a_facts.lentOut) {
			return Protocol::LoanRefusal::kLent;
		}
		return Protocol::LoanRefusal::kNone;
	}

	// Our frame held in memory while it is lent. A frame our game made at runtime (placed by a script or the console, or one
	// an encounter left standing) is not persistent: the engine frees it as its cell unloads, as our player walks or travels
	// away, and makes it anew from its record as the cell loads again. Freed, our frame walk found it no more (FrameShare::
	// SharesMade: found), its spawn was let go and the server ended its loan, so the friend wearing it, walking on with us,
	// was sent out of the suit (a 3-player session on 0.29.10: two frames placed with placeatme at Bunker Hill, the lender
	// moved away). One something else holds persistent (a quest alias, the engine's own while it is worn) stayed; any other
	// went. So our game holds the frame itself (Equipment::HoldFrame) from the offer on: it stays in memory wherever our
	// player goes, and stays shared, its loan with it. It is let go once the loan is over and nothing waits for it (a move
	// to where it was given back, what came back to be put on it), and only with its 3D in, its cell loaded: let go so, it is
	// again what every frame of a loaded cell is, and it unloads with its cell as one does. Never let go of in a cell that
	// is not loaded (the engine frees a reference whose last owner lets go there). a_held: held now. a_lent: lent or
	// offered. a_loaded: its 3D is in. a_sinceGivenUp: since an offer of it the server never confirmed was given up
	// (LEND_WAIT), none if none was: it is held HOLD_AFTER_OFFER longer, as the server may grant it late (the late
	// confirm takes it up as the word comes) and our player may be walking away before that word comes (the TLA+ model's
	// finding 4).
	constexpr auto HOLD_AFTER_OFFER = std::chrono::minutes(2);

	enum class FrameHold
	{
		kNone,
		kKeep,   // held from now on
		kLetGo,  // let go of now
	};

	constexpr FrameHold ChooseHold(bool a_held, bool a_lent, bool a_waiting, bool a_loaded, std::optional<Clock::duration> a_sinceGivenUp = std::nullopt)
	{
		if (!a_held) {
			return a_lent ? FrameHold::kKeep : FrameHold::kNone;
		}
		if (a_lent || a_waiting || !a_loaded || (a_sinceGivenUp && *a_sinceGivenUp < HOLD_AFTER_OFFER)) {
			return FrameHold::kNone;
		}
		return FrameHold::kLetGo;
	}

	// Frames held so at once, at most: as many as our game shares (FrameShare::MAX_MADE), and the ones given back and not yet
	// let go of.
	constexpr std::size_t MAX_HELD = 32;

	// A fusion core is what the engine counts as one: an AMMO, MISC or ALCH with its battery keyword
	// (PowerArmor::IsPowerArmorBattery, +987DF0; GearClass::Kind::kFusionCore, read by GearFacts::IsFusionCore), so a
	// mod's core is lent and kept as the game's own are. Never any other item: a frame holds whatever its owner stored in
	// it, and a stack of rounds is not a core. Each is kept as its own base all the way (lent, taken back, given back),
	// never turned into another.
	//
	// The two of Fallout4.esm, both ammunition: AmmoFusionCore (the console's `player.additem 75FE4`) and
	// AmmoFusionCoreNoSteal (001BBFCA), the one the game puts into a frame found in the world. In the base game, its DLC
	// and the Creation Club plugins of 1.11.240 they are the only forms with the battery keyword (measured), so the keyword
	// test decides as this id test did. The id test is kept for the shadow log (a core by keyword, not by id) and the
	// tests.
	constexpr std::uint32_t FUSION_CORE = 0x00075FE4;
	constexpr std::uint32_t FUSION_CORE_NO_STEAL = 0x001BBFCA;

	constexpr bool IsCoreId(std::uint32_t a_formID)
	{
		return a_formID == FUSION_CORE || a_formID == FUSION_CORE_NO_STEAL;
	}

	// ---- The borrower's own fusion cores -----------------------------------------------------------------------
	// The game's own "put a fusion core in", as our player activates a copy of a friend's frame that holds none, moves one of
	// their own cores into it (the rig: at the first E, before any loan), and the lend empties the copy, which destroyed it.
	// Our game reads their cores (ones with no name: the owner's lent core is always named) as they activate the copy; what
	// is gone from them a moment later and stands in the copy is what the game put in (CoresMoved), and goes back to them
	// (CoresToGiveBack), from what the copy holds, each stack at its charge: never more than was gone, never a named core,
	// never one nobody's activate put there. So nothing is made, and the owner's core is never the borrower's.

	// One stack of cores: its base, how many, and its charge (below 0: no charge noted, which is a full core: a core never
	// used has no condition of its own).
	struct CoreStack
	{
		std::uint32_t base = 0;
		std::int32_t  count = 0;
		float         charge = -1.0f;
	};

	inline bool SameCharge(float a_a, float a_b)
	{
		const auto full = [](float a_charge) { return a_charge < 0.0f ? 1.0f : a_charge; };
		return std::fabs(full(a_a) - full(a_b)) < 0.001f;
	}

	// A stack is one of our player's own cores (read as such) when its base is an AMMO, MISC or ALCH (the types the engine
	// reads the battery keyword of, +987DF0) with the battery keyword (a_battery), and it has no name: every lent core is
	// named as its owner's.
	constexpr bool IsOwnCore(GearClass::FormType a_type, bool a_battery, bool a_named)
	{
		return GearClass::BatteryType(a_type) && a_battery && !a_named;
	}

	// Whether a stack of the frame (its base, whether it is named, its charge) is the one a_want writes down. a_want is
	// one of our player's own cores as read (CoreStacksOf), so a stack of its base is a core too.
	inline bool IsStackOf(const CoreStack& a_want, std::uint32_t a_base, bool a_named, float a_charge)
	{
		return a_want.base != 0 && !a_named && a_base == a_want.base && SameCharge(a_charge, a_want.charge);
	}

	// Whether the borrower makes an item of a friend's kit: one fusion core, the one the owner tags as such and only if
	// our game's engine counts it as one too (a_coreHere: the battery keyword here; two games with different versions of
	// a mod can disagree, and then the frame is lent with no core), and power armor pieces (a_pieceHere: a piece here,
	// not a frame item) that are not tagged as the core. Anything else a kit names is not made.
	constexpr bool TakesKitItem(bool a_taggedCore, bool a_coreHere, bool a_pieceHere, bool a_coreMade)
	{
		return a_taggedCore ? a_coreHere && !a_coreMade : a_pieceHere && !a_coreHere;
	}

	// How many of one base at one charge a_stacks hold.
	inline std::int32_t CoresOf(const std::vector<CoreStack>& a_stacks, std::uint32_t a_base, float a_charge)
	{
		std::int32_t count = 0;
		for (const auto& stack : a_stacks) {
			if (stack.base == a_base && SameCharge(stack.charge, a_charge)) {
				count += stack.count;
			}
		}
		return count;
	}

	// What the entry moved: of each base and charge, as many as our player has fewer of than before (a_before, a_after),
	// and no more than the frame holds of it (a_inFrame): one dropped, sold or used before the entry completed was never
	// moved, and is never written down.
	inline std::vector<CoreStack> CoresMoved(const std::vector<CoreStack>& a_before, const std::vector<CoreStack>& a_after, const std::vector<CoreStack>& a_inFrame)
	{
		std::vector<CoreStack> out;
		for (const auto& stack : a_before) {
			if (std::ranges::any_of(out, [&](const CoreStack& a_done) { return a_done.base == stack.base && SameCharge(a_done.charge, stack.charge); })) {
				continue;  // one entry for each base and charge
			}
			const auto gone = CoresOf(a_before, stack.base, stack.charge) - CoresOf(a_after, stack.base, stack.charge);
			const auto there = CoresOf(a_inFrame, stack.base, stack.charge);
			const auto moved = (std::min)(gone, there);
			if (moved > 0) {
				out.push_back({ .base = stack.base, .count = moved, .charge = stack.charge });
			}
		}
		return out;
	}

	// Our player's cores as the main thread read them in one of its frames (FrameLoans' own count of them). The game's "put a
	// fusion core in" is made as our player activates the copy, before the activate's event reaches us (the rig, 2026-12-12:
	// the activate's event at .142, the core already in the copy at .172): read at the event, our player's cores had already
	// lost the one moved, nothing counted as moved, and the lend destroyed one core of theirs at every borrow. The insert can
	// come well before the event: an earlier press of E that the game took (the core went in) but whose activate never
	// reached us (the rig, run 3: about 2 s before the press that did). So the main thread reads them every frame a copy of
	// a friend's frame stands near and keeps the last few different readings, each with the last frame it was seen in, and
	// an activate's baseline is, of each base and charge, the most any reading seen before the activate's own frame, and
	// within SNAPSHOT_MAX_AGE frames of it, had. Too many is safe: what goes back is never more than gone from them and in
	// the copy (CoresMoved), never a named core, and a copy holds nothing of its own (emptied as it is made). A reading not
	// seen for SNAPSHOT_MAX_AGE frames (no copy near since) counts for nothing.
	struct CoreSnapshot
	{
		std::vector<CoreStack> stacks;
		std::uint64_t          frame = 0;  // the last frame this reading was seen in
		bool                   taken = false;
	};
	using CoreSnapshots = std::array<CoreSnapshot, 4>;  // newest first, each different from the one after it
	inline constexpr std::uint64_t SNAPSHOT_MAX_AGE = 600;  // about 10 s at 60 frames a second

	inline bool SameStacks(const std::vector<CoreStack>& a_a, const std::vector<CoreStack>& a_b)
	{
		return a_a.size() == a_b.size() && std::ranges::all_of(a_a, [&](const CoreStack& a_stack) {
			return std::ranges::any_of(a_b, [&](const CoreStack& a_other) {
				return a_other.base == a_stack.base && a_other.count == a_stack.count && SameCharge(a_other.charge, a_stack.charge);
			});
		});
	}

	// A read in a_frame. The same as the newest reading: that one was seen again (its frame moves on), so an unchanged count
	// never pushes an older, different one out. Another in the same frame as the newest: it replaces that one.
	inline void PushSnapshot(CoreSnapshots& a_snaps, std::vector<CoreStack> a_stacks, std::uint64_t a_frame)
	{
		if (a_snaps[0].taken && SameStacks(a_snaps[0].stacks, a_stacks)) {
			a_snaps[0].frame = (std::max)(a_snaps[0].frame, a_frame);
			return;
		}
		if (a_snaps[0].taken && a_snaps[0].frame == a_frame) {
			a_snaps[0].stacks = std::move(a_stacks);
			return;
		}
		std::move_backward(a_snaps.begin(), a_snaps.end() - 1, a_snaps.end());
		a_snaps[0] = CoreSnapshot{ .stacks = std::move(a_stacks), .frame = a_frame, .taken = true };
	}

	// The baseline for an activate seen while the main thread's count stood at a_frame: of each base and charge, the most
	// any read from an earlier frame (and not too old) saw. None: no such read, and the cores are read at the activate.
	inline std::optional<std::vector<CoreStack>> BaselineAt(const CoreSnapshots& a_snaps, std::uint64_t a_frame)
	{
		const auto counts = [&](const CoreSnapshot& a_snap) { return a_snap.taken && a_snap.frame < a_frame && a_frame - a_snap.frame <= SNAPSHOT_MAX_AGE; };
		std::optional<std::vector<CoreStack>> out;
		for (const auto& snap : a_snaps) {
			if (!counts(snap)) {
				continue;
			}
			if (!out) {
				out.emplace();
			}
			for (const auto& stack : snap.stacks) {
				if (std::ranges::none_of(*out, [&](const CoreStack& a_have) { return a_have.base == stack.base && SameCharge(a_have.charge, stack.charge); })) {
					out->push_back({ .base = stack.base, .count = 0, .charge = stack.charge });
				}
			}
		}
		if (out) {
			for (auto& stack : *out) {  // one entry per base and charge, at the most any one read had of it
				for (const auto& snap : a_snaps) {
					if (counts(snap)) {
						stack.count = (std::max)(stack.count, CoresOf(snap.stacks, stack.base, stack.charge));
					}
				}
			}
		}
		return out;
	}

	struct CoresBack
	{
		std::vector<CoreStack> give;     // what to move from the frame to our player: its base, how many, the charge of its stack
		std::int32_t           missing = 0;  // written down but no longer in the frame (used up, say): not given, nothing made in its place
	};

	// What of a_moved goes back, from what the frame holds now (a_inFrame, never the owner's named core): each at its
	// own charge first, then, a stack the entry moved having changed in the frame, of its base at any charge, never more
	// than a_moved says and never more than the frame holds.
	inline CoresBack CoresToGiveBack(const std::vector<CoreStack>& a_moved, std::vector<CoreStack> a_inFrame)
	{
		CoresBack out;
		const auto take = [&](CoreStack& a_stack, std::int32_t& a_need) {
			const auto n = (std::min)(a_need, a_stack.count);
			if (n <= 0) {
				return;
			}
			out.give.push_back({ .base = a_stack.base, .count = n, .charge = a_stack.charge });
			a_stack.count -= n;
			a_need -= n;
		};
		std::vector<std::int32_t> need;
		for (const auto& moved : a_moved) {
			auto left = moved.count;
			for (auto& stack : a_inFrame) {
				if (stack.base == moved.base && SameCharge(stack.charge, moved.charge)) {
					take(stack, left);
				}
			}
			need.push_back(left);
		}
		for (std::size_t i = 0; i < a_moved.size(); ++i) {
			for (auto& stack : a_inFrame) {
				if (stack.base == a_moved[i].base) {
					take(stack, need[i]);
				}
			}
			out.missing += need[i];
		}
		return out;
	}

	// A stack in the frame's inventory, as the kit is picked from it.
	struct KitStack
	{
		bool piece = false;  // a power armor piece (Equipment::IsPowerArmorPiece)
		bool core = false;   // a fusion core a frame runs on (the engine's battery keyword)
		bool fits = false;   // its base and mods are ones every game names (shareable), and it has few enough mods for the wire
	};

	// Which stacks go with the frame (their indexes, in order): one of every piece, and one fusion core, the first. The
	// rest (anything else stored in a frame) stays in the owner's frame. Never more than the wire carries.
	inline std::vector<std::size_t> PickKit(const std::vector<KitStack>& a_stacks)
	{
		std::vector<std::size_t> out;
		bool                     core = false;
		for (std::size_t i = 0; i < a_stacks.size() && out.size() < Protocol::MAX_LENT_ITEMS; ++i) {
			const auto& stack = a_stacks[i];
			if (!stack.fits) {
				continue;
			}
			if (stack.piece) {
				out.push_back(i);
			} else if (stack.core && !core) {
				core = true;
				out.push_back(i);
			}
		}
		return out;
	}

	// The condition the owner's piece (or core) is left at after the return: the lower of what was lent and what came
	// back, so a borrower can only wear it down. None when nothing is to change: not found (see AfterReturn), no word
	// of its condition, or none lower. A lent item with no condition of its own (a_lent -1) is at its full condition.
	inline std::optional<float> HealthAfter(float a_lent, const Protocol::ReturnedItem& a_back)
	{
		if (!a_back.found || !std::isfinite(a_back.health) || a_back.health < 0.0f || a_back.health > 1.0f) {
			return std::nullopt;
		}
		const float lent = a_lent >= 0.0f ? (std::min)(a_lent, 1.0f) : 1.0f;
		return a_back.health < lent ? std::optional<float>{ a_back.health } : std::nullopt;
	}

	// What becomes of one lent item of the owner's as a return comes in: worn down when it came back lower (HealthAfter),
	// else kept as it is. Kept too when the return says nothing of it (the borrower's game never made its copy: a mod it
	// lacks) or says it was not found: "not found" is only our game failing to find a copy, never word that the borrower
	// kept one, and taking the owner's out on it lost every lent kit at its return (0 of 6 found on the rig, after the
	// borrower's copies were worn). A copy the borrower's game could not gather is theirs to give up (FrameLoans), never
	// the owner's to lose.
	enum class Back
	{
		kKeep,
		kWear,
	};

	struct AfterBack
	{
		Back  what = Back::kKeep;
		float health = -1.0f;  // kWear's

		bool operator==(const AfterBack&) const = default;
	};

	inline AfterBack AfterReturn(float a_lent, const Protocol::ReturnedItem* a_back)
	{
		if (!a_back) {
			return {};
		}
		if (const auto health = HealthAfter(a_lent, *a_back)) {
			return { .what = Back::kWear, .health = *health };
		}
		return {};
	}

	// Where the owner's frame is put as the loan ends: moved to where the borrower left it (kMove), or left where it
	// stood when lent (kStay): the loan ended with no return (the borrower left, or their game loaded), or the place
	// they left it has no form our game knows (a DLC we lack: FormTranslate gave it none).
	enum class Place
	{
		kStay,
		kMove,
	};

	constexpr Place ChoosePlace(const Protocol::FrameReturn& a_return)
	{
		return !a_return.ended && (a_return.cell != 0 || a_return.worldspace != 0) ? Place::kMove : Place::kStay;
	}

	// The owner's frame is brought there through the console (NpcSync::MoveOwnFrame): moved onto a reference in the cell of
	// that spot first, so that it is kept in that cell. With none loaded there, it waits up to ANCHOR_WAIT (from the first
	// try with the spot in sight, a_sinceNoAnchor; none before) for one before it is moved onto our player instead, as it
	// always was: drawn at the right spot, but kept in our player's cell and unloaded with it (the rig's batch 16).
	constexpr auto ANCHOR_WAIT = std::chrono::seconds(10);
	constexpr bool OntoPlayer(std::optional<Clock::duration> a_sinceNoAnchor)
	{
		return a_sinceNoAnchor && *a_sinceNoAnchor >= ANCHOR_WAIT;
	}

	// The console's moves land a moment after they are issued (moveto, then each setpos). Until the frame reads at the spot,
	// its move still waits (FrameLoans::MoveWaiting): our status tells it parked there, not where it still stands, which
	// matched no copy in a friend's game and had them place a parked copy at the old spot for a quarter second (the rig's
	// batch 16). Landed within LANDED_WITHIN of the spot (a_distance, NaN in another place: setpos takes whole units, and
	// the engine may settle it a little), or given up after LANDING_WAIT.
	enum class Landing
	{
		kLanded,
		kWait,
		kGiveUp,
	};

	constexpr float LANDED_WITHIN = 32.0f;
	constexpr auto  LANDING_WAIT = std::chrono::seconds(2);

	inline Landing Landed(float a_distance, Clock::duration a_sinceIssued)
	{
		if (a_distance >= 0.0f && a_distance <= LANDED_WITHIN) {
			return Landing::kLanded;
		}
		return a_sinceIssued >= LANDING_WAIT ? Landing::kGiveUp : Landing::kWait;
	}

	// ---- After a load -------------------------------------------------------------------------------------

	// What a save made while our player wore a frame lent to them notes in its co-save (the LOAN record): the save holds
	// our copy of it, and the named items, and our player in it. Read back only with that save. And, worn or not, the
	// lent items forfeited in this world (MAX_FORFEITS): a record of those alone has nothing of a loan (copy, base, spawnId
	// and owner 0, no tags).
	struct Record
	{
		std::uint32_t    copy = 0;     // our copy's form ID
		std::uint32_t    base = 0;     // the frame's base
		std::uint32_t    spawnId = 0;  // the spawn it was a copy of
		std::uint32_t    owner = 0;    // whose it was
		std::vector<Tag> tags;
		std::vector<Tag> forfeited;  // from RECORD_VERSION 2

		bool operator==(const Record&) const = default;
	};

	constexpr std::size_t MAX_TAG_NAME = 255;

	// The record's layout: 1 the loan alone, 2 the forfeited tags after it (a count, then each as a loan's tag is).
	constexpr std::uint32_t RECORD_VERSION = 2;

	// Always RECORD_VERSION's layout. Of more than MAX_FORFEITS forfeited, the newest.
	inline std::vector<std::uint8_t> Encode(const Record& a_record)
	{
		std::vector<std::uint8_t> out;
		const auto word = [&](std::uint32_t a_value) {
			for (int shift = 0; shift < 32; shift += 8) {
				out.push_back(static_cast<std::uint8_t>(a_value >> shift));
			}
		};
		const auto tag = [&](const Tag& a_tag) {
			out.push_back(a_tag.slot);
			word(a_tag.base);
			out.push_back(static_cast<std::uint8_t>(a_tag.core ? 1 : 0));
			const auto length = (std::min)(a_tag.name.size(), MAX_TAG_NAME);
			out.push_back(static_cast<std::uint8_t>(length));
			for (std::size_t c = 0; c < length; ++c) {
				out.push_back(static_cast<std::uint8_t>(a_tag.name[c]));
			}
		};
		word(a_record.copy);
		word(a_record.base);
		word(a_record.spawnId);
		word(a_record.owner);
		const auto count = (std::min)(a_record.tags.size(), Protocol::MAX_LENT_ITEMS);
		out.push_back(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			tag(a_record.tags[i]);
		}
		const auto forfeits = (std::min)(a_record.forfeited.size(), MAX_FORFEITS);
		out.push_back(static_cast<std::uint8_t>(forfeits));
		for (std::size_t i = a_record.forfeited.size() - forfeits; i < a_record.forfeited.size(); ++i) {
			tag(a_record.forfeited[i]);
		}
		return out;
	}

	// None for bytes that are not one whole record in a_version's layout (and for a version this build does not know), so
	// a damaged or cut record forfeits nothing; never read past its bytes. Version 1 (saves of the builds before forfeits)
	// reads with none forfeited.
	inline std::optional<Record> Decode(const std::vector<std::uint8_t>& a_bytes, std::uint32_t a_version = RECORD_VERSION)
	{
		if (a_version < 1 || a_version > RECORD_VERSION) {
			return std::nullopt;
		}
		std::size_t at = 0;
		bool        ok = true;
		const auto byte = [&]() -> std::uint8_t {
			if (at >= a_bytes.size()) {
				ok = false;
				return 0;
			}
			return a_bytes[at++];
		};
		const auto word = [&]() {
			std::uint32_t value = 0;
			for (int shift = 0; shift < 32; shift += 8) {
				value |= static_cast<std::uint32_t>(byte()) << shift;
			}
			return value;
		};
		// A count of at most a_max, then that many tags. False for any of it not there, or not well formed.
		const auto tags = [&](std::vector<Tag>& a_out, std::size_t a_max) {
			const auto count = byte();
			if (!ok || count > a_max) {
				return false;
			}
			for (std::uint8_t i = 0; i < count; ++i) {
				Tag tag;
				tag.slot = byte();
				tag.base = word();
				const auto core = byte();
				const auto length = byte();
				if (!ok || core > 1 || a_bytes.size() - at < length) {
					return false;
				}
				tag.core = core == 1;
				tag.name.assign(reinterpret_cast<const char*>(a_bytes.data() + at), length);
				at += length;
				a_out.push_back(std::move(tag));
			}
			return true;
		};
		Record record;
		record.copy = word();
		record.base = word();
		record.spawnId = word();
		record.owner = word();
		if (!ok || !tags(record.tags, Protocol::MAX_LENT_ITEMS)) {
			return std::nullopt;
		}
		if (a_version >= 2 && !tags(record.forfeited, MAX_FORFEITS)) {
			return std::nullopt;
		}
		if (!ok || at != a_bytes.size()) {
			return std::nullopt;
		}
		// A loan's (a copy, of a base), or the forfeits alone with nothing of a loan.
		const bool loan = record.copy != 0 && record.base != 0;
		const bool forfeitsAlone = record.copy == 0 && record.base == 0 && record.spawnId == 0 && record.owner == 0 && record.tags.empty() && !record.forfeited.empty();
		if (!loan && !forfeitsAlone) {
			return std::nullopt;
		}
		return record;
	}

	// What is done after loading a save with a LOAN record. The loan itself is over by then: the server ends it when our
	// game asks for the world again after a load, and the owner's frame stands at home in their game. So our player is
	// sent out of the copy, and the copy and every named item go, in or out of a session. Only the named items when the
	// form under the copy's id is no longer that frame (made at runtime, of its base): it is not ours to remove.
	enum class AfterLoad
	{
		kNothing,
		kItems,    // the named items go
		kAll,      // our player is sent out of the copy, then the copy and the named items go
	};

	constexpr AfterLoad ChooseAfterLoad(const Record& a_record, bool a_found, std::uint32_t a_base, bool a_created)
	{
		if (a_record.copy == 0) {
			return AfterLoad::kNothing;
		}
		if (!a_found || !a_created || a_base != a_record.base) {
			return a_record.tags.empty() ? AfterLoad::kNothing : AfterLoad::kItems;
		}
		return AfterLoad::kAll;
	}
}
