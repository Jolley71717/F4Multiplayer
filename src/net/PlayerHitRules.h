#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

// A hit on our stand-in in a friend's game comes as kPlayerDamaged (Session::ApplyDamageToPlayer): an NPC their game
// runs struck it there, so our player takes the damage here. Our copy of that NPC never hurts us itself: a copy another
// game runs plays its moves and its attacks are disabled (Puppets), so every hit by an enemy a friend's game runs that
// doesn't get through this is a hit our player never takes, and that enemy can't hurt us at all.
//
// Up to 0.9.2 the hit was taken only if our copy of the NPC was there to see: loaded, alive, in our cell or worldspace
// and within RANGE. It was ignored when our copy was a corpse (the session had it dead and the host's game brought it
// back with a cell reset, ours not yet), stood outside while the friend and the NPC went through a door, had not loaded
// here, or was an NPC of a plugin our game lacks (the hit named nothing: FormTranslate makes such an attacker 0). The
// friend saw the enemy fight us; we took nothing.
//
// So a hit whose attacker isn't to be seen here is taken all the same when the friend who reported it is near us: the NPC
// stands within weapon range of our stand-in in their game, and their game runs only NPCs loaded around their player, so
// their player is within REPORTER_RANGE of us. A hit from a friend nowhere near is still ignored: their game has an NPC
// of theirs fighting a stand-in that stands nowhere near our player. Pure, so it can be tested without the game.
//
// An NPC hurts each player once, from one game's copy of it (specs/tla/NpcAttack.tla). A copy acts (its own AI, its blows
// real) where its game runs it, where nobody runs it, and where its runner's states have been silent for a while (NpcSync
// lets it go to its own AI); everywhere else it is a puppet that hurts nobody. Up to 0.29 every acting copy's blow on a
// friend's stand-in was passed on as well: while nobody ran an NPC (it had just loaded, or was being handed over), while a
// takeover's news crossed, and while a bad connection left our copy on its own AI, our player took its blows here and the
// same NPC's blows there, twice. Now a game passes on only the blows of an NPC it runs (Forward), the server only those
// from the NPC's runner, and a game whose own copy acts ignores the friend's (kActsHere), and for ACTED_GRACE after it
// stopped: those were made while it hurt us itself (a stalled link's backlog comes in a burst as the states come back).
namespace PlayerHits
{
	// How long after our copy of an NPC became a puppet again its friends' blows on our stand-in are still ignored: longer
	// than such a blow's trip here, made while ours acted.
	constexpr std::chrono::steady_clock::duration ACTED_GRACE = std::chrono::seconds{ 1 };

	constexpr float RANGE = 10000.0f;           // about 140 m: a sniper rifle's reach
	constexpr float REPORTER_RANGE = 20000.0f;  // the NPC within RANGE of our stand-in there, their player within RANGE of the NPC

	// Our copy of the NPC that hit our stand-in.
	enum class Attacker : std::uint8_t
	{
		kUnnamed,    // the hit names no NPC: one of a plugin our game (or the session's table) lacks
		kNotHere,    // no such actor here, or not loaded
		kDead,       // dead here (the session had it dead; the friend's game has it alive again)
		kElsewhere,  // in another cell or worldspace
		kFar,        // farther than RANGE
		kHere,       // loaded, alive, in our cell or worldspace, within RANGE
		kActsHere,   // ... and it runs its own AI here (ours, nobody's, or let go): its own blows reach our player here
	};

	// Whether our copy of an NPC acts here: not a puppet, or a puppet for less than ACTED_GRACE (a_sincePuppet: since it
	// was registered; none known: long since).
	constexpr bool ActsHere(bool a_puppet, std::optional<std::chrono::steady_clock::duration> a_sincePuppet)
	{
		return !a_puppet || (a_sincePuppet && *a_sincePuppet < ACTED_GRACE);
	}

	// Whether a blow on a friend's stand-in in our world is passed on to them: our own (friendly fire), or one by an NPC our
	// game runs (a_owner the player whose game runs it as our table has it, a_local ours), or by a spawn of our own (only
	// its owner's game has the real one). An NPC another game runs, or nobody does, hurts them in their own game.
	constexpr bool Forward(bool a_byPlayer, bool a_ownSpawn, std::uint32_t a_owner, std::uint32_t a_local)
	{
		return a_byPlayer || a_ownSpawn || (a_local != 0 && a_owner == a_local);
	}

	// Whether the server passes a friend's report of a blow on a stand-in on: by its player, by a spawn of theirs (checked
	// apart), or by an NPC the reporter runs on the server's record (a_runner: 0 when nobody does).
	constexpr bool FromRunner(bool a_byPlayer, std::uint32_t a_runner, std::uint32_t a_reporter)
	{
		return a_byPlayer || (a_runner != 0 && a_runner == a_reporter);
	}

	struct Facts
	{
		bool                 byPlayer = false;  // the friend hit us themselves (friendly fire): always taken
		Attacker             attacker = Attacker::kNotHere;
		std::optional<float> reporterApart;  // how far the reporting friend's stand-in is from our player, if in our cell or worldspace
	};

	enum class Verdict : std::uint8_t
	{
		kTake,
		kTakeUnseen,  // taken, though the attacker isn't to be seen here: the reporter is near
		kIgnore,
	};

	constexpr Verdict Judge(const Facts& a_facts)
	{
		if (a_facts.byPlayer || a_facts.attacker == Attacker::kHere) {
			return Verdict::kTake;
		}
		if (a_facts.attacker == Attacker::kActsHere) {
			return Verdict::kIgnore;
		}
		if (a_facts.reporterApart && *a_facts.reporterApart < REPORTER_RANGE) {
			return Verdict::kTakeUnseen;
		}
		return Verdict::kIgnore;
	}

	constexpr const char* Name(Attacker a_attacker)
	{
		switch (a_attacker) {
		case Attacker::kUnnamed:
			return "an NPC our game can't name";
		case Attacker::kNotHere:
			return "not here";
		case Attacker::kDead:
			return "dead here";
		case Attacker::kElsewhere:
			return "in another cell";
		case Attacker::kFar:
			return "too far";
		case Attacker::kHere:
			return "here";
		case Attacker::kActsHere:
			return "here on its own AI (it hurts us itself)";
		}
		return "?";
	}
}
