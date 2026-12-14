#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

// Creatures that walk with an NPC, seen by friends (GitHub #813: a friend saw the host's provisioner walk its supply line,
// and not the pack brahmin beside it).
//
// A supply line's brahmin is a reference the host's game makes at run time: WorkshopParentScript.CaravanActorBrahminCheck
// (run from the provisioner's WorkshopNPCScript.OnLoad, and from TurnOnCaravanActor) places one of its CaravanBrahmin
// property (WorkshopCaravanBrahmin, 00114A66 in Fallout4.esm) at the provisioner with PlaceAtMe, makes the provisioner its
// owner (SetActorRefOwner), puts it in the quest's CaravanBrahminAliases collection and links it to the provisioner with
// SetLinkedRef(provisioner, WorkshopLinkFollow): its follow package walks it after whatever that link names. No friend's
// game has it. Spawns shares a runtime NPC only while it fights, as a random encounter's, a shared radiant's or a host's
// settler: the brahmin is none of those (it is calm, no encounter's alias holds it, it is linked to no workbench and has no
// command keyword), so it was never shared, while the provisioner (a plugin's NPC, or a host's recruit shared as a settler)
// was.
//
// The rule reads the game's data, not a list of the base game's forms, so a mod's caravan or a pet that follows its owner
// the same way is shared too: our runtime creature (a race the player can't talk to, RACE_DATA "allow PC dialogue" clear,
// as QuestActors reads it; never a vertibird, which is ridden), calm, one of whose linked references is a living actor
// our game runs for the session (a plugin's NPC NpcSync names us the runner of, or one of our own spawns) standing in its
// space within LEAD_RANGE. It goes as a plain spawn: the friend's game places a copy and our states move it beside its
// copy of the leader. Shared by the game that runs the leader, so a creature goes with whoever moves the NPC it follows.
// At most MAX_SHARED at once, so a crowd of pack animals never takes a fight's places; past them one waits (said once).
//
// These are the rules, game-free, for the tests.
namespace LedCreatures
{
	// Led creatures a game shares at once, of its MAX_SPAWNS_PER_PLAYER: a settlement's passing provisioners, never a fight's
	// worth.
	inline constexpr std::size_t MAX_SHARED = 8;

	// How far from its leader a creature stands at most to be shared as led: a follow package keeps it a few hundred units
	// behind, and a link to an actor farther off is no lead.
	inline constexpr float LEAD_RANGE = 2048.0f;

	struct Facts
	{
		bool creature = false;       // its live race allows no PC dialogue
		bool vertibird = false;      // its live race is VertibirdRace: ridden, never led
		bool fights = false;         // in combat or hostile to our player: a fight's spawn already (Spawns' own rule), not this one's
		bool leader = false;         // one of its linked references is a living actor, not our player nor a friend's stand-in
		bool leaderRunHere = false;  // ...that our game runs for the session
		bool leaderNear = false;     // ...in the same cell or worldspace, within LEAD_RANGE (Near)
	};

	[[nodiscard]] constexpr bool Near(bool a_sameSpace, float a_dx, float a_dy, float a_dz)
	{
		return a_sameSpace && a_dx * a_dx + a_dy * a_dy + a_dz * a_dz <= LEAD_RANGE * LEAD_RANGE;
	}

	[[nodiscard]] constexpr bool Led(const Facts& a_facts)
	{
		return a_facts.creature && !a_facts.vertibird && !a_facts.fights && a_facts.leader && a_facts.leaderRunHere && a_facts.leaderNear;
	}

	enum class Verdict : std::uint8_t
	{
		kNo,     // not a led creature
		kShare,  // shared, a plain spawn
		kWait,   // a led creature, but MAX_SHARED are shared already: not now (said once)
	};

	// a_shared: our led creatures shared now (offered or granted).
	[[nodiscard]] constexpr Verdict Decide(const Facts& a_facts, std::size_t a_shared)
	{
		if (!Led(a_facts)) {
			return Verdict::kNo;
		}
		return a_shared < MAX_SHARED ? Verdict::kShare : Verdict::kWait;
	}

	// The first fact that keeps a creature from being led, for the log and the dev channel's readout ("none" when it is
	// led). In the order Led reads them, the leader first: a creature linked to no living actor is no case of this rule.
	[[nodiscard]] constexpr std::string_view Failing(const Facts& a_facts)
	{
		if (!a_facts.leader) {
			return "no living actor linked";
		}
		if (!a_facts.creature) {
			return "not a creature (its race allows PC dialogue)";
		}
		if (a_facts.vertibird) {
			return "a vertibird";
		}
		if (a_facts.fights) {
			return "fighting or hostile (a fight's spawn)";
		}
		if (!a_facts.leaderRunHere) {
			return "its leader is not run by our game";
		}
		if (!a_facts.leaderNear) {
			return "its leader is not near it in its space";
		}
		return "none";
	}
}
