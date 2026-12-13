#pragma once

#include <chrono>
#include <cstdint>

// An NPC taken over mid-fight (NpcSync::ApplyOwners) regenerated out of combat in the new runner's game until its AI joined
// the fight: a raider the joiner took over with its first hit rose 209 -> 329 over 7 s, +6.5 every 0.27 s, and stopped as
// it read inCombat (rig, 2026-12-09). Read from the 1.11.240 code:
// - Health's regen rate (+CC8E40, ID 2230977) is HealRate x 0.01 x the actor's permanent health, multiplied by
//   CombatHealthRegenMult (0 for most NPCs) only while the actor is in combat (Actor vtable 0xFE, IsInCombat); out of combat
//   the full rate runs. Health's regen (+CC8990, ID 2230971) restores nothing while its pause (+CC92A0) still runs.
// - A copy is a puppet: its combat update never runs here (PuppetCombat.h), so it is out of combat in our game. Handed its
//   own AI at the takeover, it takes seconds to find the fight by itself, at the full out-of-combat rate meanwhile.
// So at the takeover of a copy in a fight, its fight is started at once as Papyrus's Actor.StartCombat does (+10FBD30 ->
// the task queue's start-combat +C46B90, ID 2229207: queued, any thread) against the foe picked here (only one our player fought: PickFoe), and until the engine
// has it in combat its health regen is paused every frame (+D0D2B0, ID 2232004: the process's pause for an actor value,
// raised only, capped at fHealthRegenDelayMax), for HOLD_MAX at most. Kept free of the game so it can be tested.
namespace TakeoverFight
{
	using Clock = std::chrono::steady_clock;

	// The longest the regen is held for an AI that does not join the fight (it then regenerates as the game has it).
	constexpr auto HOLD_MAX = std::chrono::seconds(10);
	// The pause renewed every frame, in seconds: it outlasts a slow frame, and runs out a second after the hold ends.
	constexpr float PAUSE = 1.0f;

	// What our game knows of the copy as it is taken over.
	struct Facts
	{
		bool mirrored = false;     // it was our mirror of its old runner's (its combat update never ran here)
		bool dead = false;         // dead or down here
		bool weaponDrawn = false;  // its old runner's last state had its weapon out (StateFlags::kWeaponDrawn)
		bool foughtByUs = false;   // our player hit it lately (NpcHold::FoughtLately: the hit that took it over)
	};

	// Whether it was in a fight as it came to us: a mirror, alive, its weapon out there or fought by our player here.
	constexpr bool MidFight(const Facts& a_facts)
	{
		return a_facts.mirrored && !a_facts.dead && (a_facts.weaponDrawn || a_facts.foughtByUs);
	}

	enum class Foe
	{
		kNone,       // nobody it is hostile to that we know of: its regen is held, its AI finds its fight itself
		kOurPlayer,  // our player
		kOldRunner,  // its old runner's stand-in here (the player whose game ran it: what it fought there, most likely)
	};

	// Who its fight is started against: only one our player fought (the hit that took it over) has a fight started. Its old
	// runner's game does not say whether it was in combat there (ActorState has no such flag), and a weapon out alone is no
	// fight (an alert NPC, a talk-first standoff): forced into combat with us it would end a sneak or a talk the player never
	// started. Those only have their regen held, and their AI finds its fight itself, if any. Fought by us: our player if it
	// is hostile to us; else its old runner's player, if it is hostile to them; else nobody.
	constexpr Foe PickFoe(bool a_foughtByUs, bool a_hostileToUs, bool a_hostileToOldRunner)
	{
		if (!a_foughtByUs) {
			return Foe::kNone;
		}
		if (a_hostileToUs) {
			return Foe::kOurPlayer;
		}
		return a_hostileToOldRunner ? Foe::kOldRunner : Foe::kNone;
	}

	enum class Hold
	{
		kKeep,    // not in combat yet: its regen paused again this frame
		kJoined,  // the engine has it in combat: the combat multiplier holds its regen from now
		kRanOut,  // HOLD_MAX passed and its AI never joined a fight: let go
	};

	constexpr Hold Judge(bool a_inCombat, Clock::duration a_since)
	{
		if (a_inCombat) {
			return Hold::kJoined;
		}
		return a_since >= HOLD_MAX ? Hold::kRanOut : Hold::kKeep;
	}
}
