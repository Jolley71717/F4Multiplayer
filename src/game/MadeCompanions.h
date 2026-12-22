#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

// Companions a game makes at run time, seen by friends (GitHub #927: a robot built at Automatron's robot workbench stood in
// its builder's game alone).
//
// A companion of the game's files (Dogmeat, Ada) is a plugin's reference: every game has it, and NpcSync and Companions say
// whose it is. The robot workbench makes its robot with a new reference, which no friend's game has. Spawns shares a
// runtime NPC only while it fights or by a rule of its own, and never one that is our companion: so a built robot was shared
// by nobody, recruited or not, unless a fight had shared it before it was recruited.
//
// The rule reads the game's data, not Automatron's forms, so a mod's companion made the same way is shared too: our runtime
// NPC that is our companion now (CurrentCompanionFaction), has been one (HasBeenCompanionFaction: dismissed), or can be one
// by its record (its base lists CurrentCompanionFaction, at rank -1 until it is recruited, as every companion's and workbench
// robot's does: built and not recruited yet). It goes as a plain spawn, calm or not: the friend's game places a copy, and
// our states, parts and health move it. One shared stays shared under its id as it is recruited and dismissed, so a friend
// never has two of it.
//
// A settlement can hold a crowd of built robots: at most MAX_SHARED of them are shared calm at once, so they never take a
// fight's places. The companion that walks with our player is never made to wait for those.
//
// These are the rules, game-free, for the tests.
namespace MadeCompanions
{
	// Companions made at run time a game shares at once while calm, of its MAX_SPAWNS_PER_PLAYER.
	inline constexpr std::size_t MAX_SHARED = 8;

	struct Facts
	{
		bool alive = false;    // not dead, nor lying down
		bool current = false;  // our player's companion now
		bool been = false;     // has been one: dismissed
		bool canBe = false;    // its record lists the companions' faction
		bool fights = false;   // in combat or hostile to our player
	};

	// Of the companions' kind at all, dead or alive.
	[[nodiscard]] constexpr bool Is(const Facts& a_facts)
	{
		return a_facts.current || a_facts.been || a_facts.canBe;
	}

	enum class Verdict : std::uint8_t
	{
		kNo,     // none of this rule's
		kShare,  // shared, a plain spawn
		kWait,   // one of them, calm and not with our player, but MAX_SHARED are shared already: not now (said once)
	};

	// a_shared: those of ours shared now (offered or granted).
	[[nodiscard]] constexpr Verdict Decide(const Facts& a_facts, std::size_t a_shared)
	{
		if (!a_facts.alive || !Is(a_facts)) {
			return Verdict::kNo;
		}
		return a_facts.current || a_facts.fights || a_shared < MAX_SHARED ? Verdict::kShare : Verdict::kWait;
	}

	// What it is to our player, for the log.
	[[nodiscard]] constexpr std::string_view Name(const Facts& a_facts)
	{
		return a_facts.current ? "our companion" : a_facts.been ? "a companion of ours, dismissed" : a_facts.canBe ? "one that can be a companion" : "no companion";
	}

	// Our copy of a friend's one: whether its activation is to be blocked. Talked to, the copy offers what the original does
	// ("come with me"), and our game would make it our companion: a second one, walking off from its owner's. Dead it is a
	// corpse as any, open to be searched.
	[[nodiscard]] constexpr bool BlocksCopy(const Facts& a_facts)
	{
		return a_facts.alive && Is(a_facts);
	}
}
