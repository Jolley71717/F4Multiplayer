#pragma once

// Deaths and NPCs the game won't let die (essential: at the end of their health they go down, bleed out and
// get up). Dogmeat, taken for dead as he went down, went on the session's dead list and its saves, was killed
// in the host's game every time it hosted and run by nobody, so the others never saw him. WorldSync's rules,
// kept free of the game so they can be tested.
namespace RemoteDeath
{
	// Whether an actor the game calls dead (a death event, or found dead) only went down and gets up again.
	// a_down: its life state is down (essential-down, bleeding out, unconscious, restrained). a_essential: the
	// game won't let it die. a_dying: its life state is dying or dead. An essential one really dying was killed
	// by a quest's script, which kills even those: that death is real.
	constexpr bool GetsUp(bool a_down, bool a_essential, bool a_dying)
	{
		return a_down || (a_essential && !a_dying);
	}

	// What our game does with a death heard of from the session.
	enum class Kill
	{
		kDone,   // already dead here
		kHold,   // it can't die here yet (essential): kept, and tried again
		kLater,  // not loaded: tried again when it is
		kNow,    // killed now
	};

	// a_deadHere: it is dead in our game. a_essential: our game won't let it die (a console kill only knocks it
	// down). A death held while it is essential isn't forgotten: a quest that kills an essential NPC in one game
	// can still flag it essential in ours for a while, and once the flag goes it dies here too. One the session
	// has by mistake is undone by the server, and the owner it then gets cancels ours (WorldSync::OnActorOwners).
	constexpr Kill Decide(bool a_deadHere, bool a_essential, bool a_loaded)
	{
		if (a_deadHere) {
			return Kill::kDone;
		}
		if (a_essential) {
			return Kill::kHold;
		}
		return a_loaded ? Kill::kNow : Kill::kLater;
	}

	// Whether the death is off our pending list: only once it is dead here.
	constexpr bool Settled(Kill a_kill)
	{
		return a_kill == Kill::kDone || a_kill == Kill::kNow;
	}
}
