#pragma once

#include "game/DownRules.h"

#include <cstdint>

// A friend's copy of an NPC that is down in the game that runs it (Protocol::ActorLife). An NPC down and getting up again
// (essential-down: a protected or essential NPC at the end of its health, a companion downed; bleeding out) is one the
// engine's IsDead answers true for, and up to 0.28 its runner sent no states of it while it lay there, and no health
// either (WorldSync's ShareHealth, TrySetHealth): the friends' copies stood on, fighting, and their relayed blows were
// refused in the runner's game ("it is dead here"). Scribe Haylen, knocked down in the host's game by the joiner's ghouls,
// stood and fought in the joiner's (rig, 2026-12-02). Now the runner sends its states while it is down, saying so, and each
// copy lies down with it (Puppets::SetNpcDown: the engine's own downed pose, as a friend's stand-in lies for its downed
// friend) and gets up with it. Kept free of the game so it can be tested; NpcSync puts it to the engine.
namespace CopyDown
{
	// Whether the game that runs an NPC sends its states (NpcSync::SendOwnedStates): alive, or down (a_isDead: the engine's
	// IsDead(false); a_lifeState its ACTOR_LIFE_STATE). Dead or dying, unconscious or restrained: none, as before (nothing
	// of a corpse moves; an unconscious one's copy is left as it is, DESIGN.md's "ghost and unconscious" choice).
	[[nodiscard]] constexpr bool Sends(bool a_isDead, std::int32_t a_lifeState)
	{
		return !a_isDead || DownRules::IsDownState(a_lifeState);
	}

	// ... and whether it says down (Protocol::ActorLife::kDown).
	[[nodiscard]] constexpr bool SaysDown(bool a_isDead, std::int32_t a_lifeState)
	{
		return a_isDead && DownRules::IsDownState(a_lifeState);
	}

	enum class Act : std::uint8_t
	{
		kNone,
		kPutDown,  // its runner's is down and ours stands: down with it
		kStandUp,  // its runner's is up and ours lies down for it: up with it
	};

	// What becomes of our copy (NpcSync::UpdateMirrors, every frame it is mirrored). a_runnerDown: its runner's latest state
	// says down. a_deadHere: the engine's IsDead for our copy (true for one down too). a_heldDown: ours lies down for its
	// runner's (Puppets::IsNpcDown). One down or dead here of its own (a blow of ours on a copy essential only here) is left
	// to the engine, and so is one that died since we laid it down (the runner's death: the session's kill).
	[[nodiscard]] constexpr Act Decide(bool a_runnerDown, bool a_deadHere, bool a_heldDown)
	{
		if (a_runnerDown) {
			return a_deadHere ? Act::kNone : Act::kPutDown;
		}
		return a_heldDown ? Act::kStandUp : Act::kNone;
	}

	// Whether a copy the engine calls dead is still mirrored: one lying down for its runner's is (put where its runner's
	// lies, and stood up with it). Any other is let go, as before ("dead here").
	[[nodiscard]] constexpr bool KeepsMirror(bool a_deadHere, bool a_heldDown)
	{
		return !a_deadHere || a_heldDown;
	}

	// Whether a copy lying dead here while its runner's states come is heard as dead here and alive there (CopyRevive: raised).
	// Not while its runner's says down: down is alive there, and ours lies down with it.
	[[nodiscard]] constexpr bool HeardDeadHere(bool a_deadHere, bool a_runnerDown)
	{
		return a_deadHere && !a_runnerDown;
	}
}
