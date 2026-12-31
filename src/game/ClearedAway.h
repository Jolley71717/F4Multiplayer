#pragma once

#include <cstdint>

// Another player's game runs this settlement (common/SettlementRunners.h), and in that player's world some of its own things (a
// tree, a wreck, a heap of junk) were scrapped before the session (common/ClearedJunk.h). In ours they stand, inside what that
// player built. For the session our game hides them the way it puts our own pieces away (PutAway.h): the 3D culled and the collision of its bodies
// off. Never disabled, deleted, scrapped, moved or linked: neither is part of a saved reference, so a save made meanwhile holds
// each as it was, and nothing has to be undone in a save hook or as its cell goes. PutAway::Away keeps the book of them.
//
// The collision is always switched off, whatever bPutAwayWalkThrough says: here nothing of the other player's stands in the same
// shape at the same spot, so what is left solid would be a wall nobody sees. A loose thing that rested on one falls.
//
// Which references may be hidden is judged here, in our own world, not taken on the other player's word: only what our own
// game would let a player scrap there. Tests: tests/ClearedJunkTests.cpp.
namespace ClearedAway
{
	// A physics body's flags (hknpBody::m_flags): fixed (1) or keyframed (4), or physics moves it. The engine's own test
	// (bhkNPCollisionObject::SetMotionType).
	[[nodiscard]] constexpr bool Moves(std::uint32_t a_bodyFlags) { return (a_bodyFlags & 0x5) == 0; }

	struct Facts
	{
		bool ownPiece = false;   // a plugin's reference, the same in every game (Protocol::IsShareableRef)
		bool standing = false;   // neither switched off nor deleted in our world
		bool actor = false;
		bool combined = false;   // the cell's precombined mesh holds it: that is what is seen of it, and culling its own 3D hides nothing
		bool scrappable = false;  // our game lets a player scrap it (workshop mode's own test), and workshop mode builds or scraps its object
		bool quest = false;      // a quest holds it (an alias)
		bool switched = false;   // an enable parent switches it: the game shows and hides it by itself
		bool scripted = false;   // a script is on it: it may be used (a door, a machine), or count for something
		bool holdsItems = false;  // something is in it: hidden, nobody could reach it
		bool movable = false;    // its bodies move (not fixed or keyframed): without collision it would fall, and where it lands is saved
		bool inArea = false;     // it stands in that workbench's build area
	};

	enum class Verdict : std::uint8_t
	{
		kHide,
		kGone,        // not standing in our world either: nothing to do
		kNotOurs,     // no plugin's reference, or an actor
		kNotJunk,     // our game lets nobody scrap it, or a quest, a switch or a script has it
		kHoldsItems,
		kMovable,
		kElsewhere,   // outside that settlement
		kCombined,
		kWaits,       // its bodies aren't all made yet (never Judge's answer)
		kCount,
	};

	[[nodiscard]] constexpr const char* NameOf(Verdict a_verdict)
	{
		switch (a_verdict) {
		case Verdict::kHide:
			return "hidden";
		case Verdict::kGone:
			return "gone";
		case Verdict::kNotOurs:
			return "notAPlugins";
		case Verdict::kNotJunk:
			return "notJunk";
		case Verdict::kHoldsItems:
			return "holdsItems";
		case Verdict::kMovable:
			return "movable";
		case Verdict::kElsewhere:
			return "elsewhere";
		case Verdict::kCombined:
			return "combined";
		case Verdict::kWaits:
			return "waits";
		default:
			return "?";
		}
	}

	[[nodiscard]] constexpr Verdict Judge(const Facts& a_facts)
	{
		if (!a_facts.ownPiece || a_facts.actor) {
			return Verdict::kNotOurs;
		}
		if (!a_facts.standing) {
			return Verdict::kGone;
		}
		if (a_facts.combined) {
			return Verdict::kCombined;
		}
		if (!a_facts.inArea) {
			return Verdict::kElsewhere;
		}
		if (!a_facts.scrappable || a_facts.quest || a_facts.switched || a_facts.scripted) {
			return Verdict::kNotJunk;
		}
		if (a_facts.holdsItems) {
			return Verdict::kHoldsItems;
		}
		return a_facts.movable ? Verdict::kMovable : Verdict::kHide;
	}

	// Whether our game hides what is cleared at a workbench. a_switch: bPutAwayOwnSettlements, as for our own pieces; a_runner: whose
	// game runs the settlement (0: no friend's, and the host's own scraps are made in every world as ever).
	[[nodiscard]] constexpr bool HidesAt(bool a_switch, bool a_inSession, std::uint32_t a_runner, std::uint32_t a_us)
	{
		return a_switch && a_inSession && a_runner != 0 && a_runner != a_us;
	}
}
