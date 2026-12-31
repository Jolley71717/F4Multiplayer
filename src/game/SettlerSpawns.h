#pragma once

#include "Protocol.h"

#include <cstdint>

// The settlers the host's game made at run time, seen by friends (the shared workshop, bSharedWorkshop). A settlement's
// first settlers are a plugin's references, the same in every game, and NpcSync mirrors them. One a recruitment beacon
// brought, or a quest moved in, is a reference the host's game made (Protocol::IsSpawnRef): no friend's game has it, and
// until now a friend saw it only while it fought (a fight's spawn). At a settlement the host's game runs it is shared calm,
// from the moment the host's game has it loaded, as a spawn of a kind of its own (Protocol::SpawnKind::kSettler) that names
// its workbench where a quest actor names its quest: a friend's game places a copy and the host's game's states move it, as
// for any spawn. The host's game names it among its settlers under its spawn id (common/SettlerRoster.h), so a friend's
// workshop mode offers Command on the copy, and a friend's job for it (SettlerRequests.h) names it by its spawn id.
//
// A settlement has twenty settlers or more and a game shares at most Protocol::MAX_SPAWNS_PER_PLAYER spawns, a fight's worth.
// So a settler takes none of those: the kind has Protocol::MAX_SETTLER_SPAWNS_PER_PLAYER places of its own, counted apart
// in the game's own book (SpawnBook::Ours) and by the server, and a fight at a full settlement still has its whole share.
// The host's game and friends who run settlements of their own (SettlementRunners.h) have these places between them, first
// come: the session's share is one game's (SpawnPlaces.h). What it costs: one Spawn
// message (about 45 bytes) per settler when it is first shared and in each welcome, its states at the NPC stream's rate
// while the host's game has it loaded, and one more actor in each friend's game near it.
//
// These are the rules of the three ends (the host's game, the server, a friend's game), game-free, for the tests.
namespace SettlerSpawns
{
	[[nodiscard]] constexpr bool IsSettler(Protocol::SpawnKind a_kind)
	{
		return a_kind == Protocol::SpawnKind::kSettler;
	}

	// ---- A settlement's animals ------------------------------------------------------------------------------
	//
	// A brahmin the daily update brings with a recruit (WorkshopParentScript.CreateActor with bBrahmin), one bought of the
	// travelling vendor, an animal let out of a cage or bought: each is made the workshop's own as a settler is
	// (AddActorToWorkshop), and no script gives it the command keyword. Shared as its settlers are by the
	// game that runs the settlement, and everybody else's own put away as theirs (PutAway.h). By its link and its race, never by a list of forms. Whether it is hostile
	// is not asked: an untamed one turns from calm to hostile and back, and stays what it is.
	struct AnimalFacts
	{
		bool creature = false;   // its live race allows no PC dialogue (QuestActors::RACE_ALLOWS_DIALOGUE)
		bool vertibird = false;  // ...and is the vertibird's
		bool piece = false;      // a turret, a robot or an armor rack: an actor workshop mode builds, its race may read as a creature
		bool led = false;        // linked to a living actor: a supply line's pack brahmin (LedCreatures.h), one a vendor still leads.
		                         // Asked anew at each look, for a sale takes that link off after the workshop's is on
	};

	[[nodiscard]] constexpr bool Animal(const AnimalFacts& a_facts)
	{
		return a_facts.creature && !a_facts.vertibird && !a_facts.piece && !a_facts.led;
	}

	// ---- The game that runs the settlement: which of its runtime NPCs is a settler to share ------------------

	struct Facts
	{
		bool          serves = false;            // the rule is in force, and our game runs the settlement (the host's, or a friend's own: SettlementRunners)
		std::uint32_t bench = 0;                 // what the actor is linked to as a workshop's own (WorkshopItemKeyword), 0: nothing
		bool          benchIsWorkbench = false;  // ...and that is a settlement's workbench
		bool          benchOurs = false;         // ...which our player owns
		bool          alive = false;
		bool          companion = false;         // our player's companion now: the companion handling's, never a settler's
		bool          commandable = false;       // our workshop mode offers Command on it: the engine's command keyword on the live
		                                         // actor (the roster's test): no turret, brahmin or anything else linked there
		bool          animal = false;            // ...or it is one of the settlement's animals (Animal)
		bool          built = false;             // a robot (its live race's keyword): a piece workshop mode builds, shared as the pieces are
	};

	// What a game knows of the workbench its actor is linked to: whose game runs the settlement (0: no friend is named for it),
	// which player ours is, whether our player owns the workbench in our world, and whether our game is the host's own with
	// the rule in force. Ours alone decides benchOurs: who runs the settlement is serves' to say, in a friend's game as in the
	// host's.
	[[nodiscard]] constexpr Facts FactsAt(std::uint32_t a_bench, bool a_workbench, std::uint32_t a_runner, std::uint32_t a_us, bool a_owns, bool a_servesAsHost)
	{
		Facts facts;
		facts.serves = a_runner != 0 ? a_runner == a_us : a_servesAsHost;
		facts.bench = a_bench;
		facts.benchIsWorkbench = a_workbench;
		facts.benchOurs = a_workbench && a_owns;
		return facts;
	}

	// The workbench to name the actor's spawn with, 0 when it is not shared as a settler. A workbench a plugin places only
	// (the same reference in every game): one made at run time names nothing a friend's game has.
	[[nodiscard]] constexpr std::uint32_t BenchToName(const Facts& a_facts)
	{
		const bool settler = a_facts.serves && a_facts.alive && !a_facts.companion && (a_facts.commandable || a_facts.animal) && !a_facts.built && a_facts.benchIsWorkbench && a_facts.benchOurs &&
		                     Protocol::IsShareableRef(a_facts.bench);
		return settler ? a_facts.bench : 0;
	}

	// How a settler is offered, given whether a settler's place is free and whether it fights now (or is hostile to our
	// player: what makes any runtime NPC a fight's spawn).
	enum class As : std::uint8_t
	{
		kSettler,  // calm or fighting: one of the settlers' places
		kFight,    // no settler's place left, and it fights: as before the rule, one of a fight's places (a plain spawn)
		kWait,     // no settler's place left, and calm: not shared now (said once in the log, counted)
	};

	[[nodiscard]] constexpr As OfferAs(bool a_settlerRoom, bool a_fights)
	{
		return a_settlerRoom ? As::kSettler : a_fights ? As::kFight : As::kWait;
	}

	// ---- The server and a friend's game: whose word a settler is ---------------------------------------------

	// A spawn as it is taken: a settler only when it may be one. The server allows, under the rule, the game's that
	// runs the settlement it names (no other may take the settlers' places); a receiving game allows one that names a
	// workbench in its own files. Anything else is a plain spawn, placed as any.
	[[nodiscard]] constexpr Protocol::Spawn Taken(Protocol::Spawn a_spawn, bool a_allowed)
	{
		if (IsSettler(a_spawn.kind) && !a_allowed) {
			a_spawn.kind = Protocol::SpawnKind::kPlain;
			a_spawn.quest = 0;
			a_spawn.alias = 0;
		}
		return a_spawn;
	}
}
