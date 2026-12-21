#pragma once

#include "game/RemoteEdits.h"
#include "game/RetryBudget.h"

#include <chrono>
#include <optional>

// Where our copy of an NPC a friend's game runs stands, against where their game has it: whether ours is moved to
// theirs (NpcSync's BringIn), and whether ours is mirrored from there (UpdateMirrors). Each game's own story can
// leave the same NPC in different places: the host finished Concord, so its Preston stands in Sanctuary, while
// ours still waits in the museum with its 3D loaded. Kept free of the game so it can be tested.
namespace NpcPlace
{
	using RemoteEdits::Spot;

	// Of our player: the owner's copy is right here, ours is in some unloaded cell or in another space.
	constexpr float BRING_IN_RANGE = 3000.0f;
	// Outdoors, the owner's copy this far from ours (it fast traveled or was moved by a script): ours isn't dragged across
	// the map (where nothing may be loaded); it runs its own AI meanwhile. Not in an interior: the whole cell is loaded
	// (LostWhy).
	constexpr float MAX_FOLLOW_DISTANCE = 4096.0f;  // one exterior cell
	// No states for this long (the owner's game is paused, loading or gone): ours runs its own AI until they come back.
	constexpr std::chrono::steady_clock::duration LOST_AFTER = std::chrono::seconds{ 3 };

	// Our copy of the NPC, as our game has it.
	struct Ours
	{
		bool exists = false;       // the NPC is in our game (a shareable ref)
		bool off = false;          // switched off here: switching it on comes first (SwitchOn)
		bool unusable = false;     // deleted, dead or the player
		bool loaded = false;       // its 3D is loaded
		Spot at;                   // its cell or world, and where in it
		bool companion = false;    // our own companion: it follows us here
		bool inScene = false;      // in a scene here: our own story is using it while it is loaded (InOurScene)
		bool fightingUs = false;   // its combat target is our player
		bool talkingToUs = false;  // the NPC in our player's conversation
		bool holdsUs = false;      // the engine's speaker in our player's conversation, or in the scene our player is in
	};

	enum class Why
	{
		kHere,          // loaded where the owner's copy is: mirrored from there, nothing to move
		kOwnerIndoors,  // the owner's copy is in an interior (or nowhere): only one outdoors near us, or in the interior we are in, is brought in
		kNotNearUs,     // our player is indoors, in another world, or farther than BRING_IN_RANGE from the owner's copy
		kCannot,        // ours is not in our game, is off, dead or deleted, or is the player
		kBusy,          // ours is our companion, in a scene here near us, fighting us, talking to us or holding us: it stays with us
		kOwnerAway,     // the owner's stand-in is not beside where their game has it: only their word for it
		kMove,          // moved to where the owner's copy stands, and mirrored from there
	};

	// Whether a scene holds ours here as our own story's. The engine keeps an actor's scene on the reference itself
	// (Actor::GetCurrentScene, +C5C370, ID 2229645, reads an extra data whatever the actor's 3D), so a scene can hold
	// one in a cell no one has loaded. A shared quest's stage that our game took from the session starts its scene here
	// too. Stage 1 of the Diamond City quest (000190BC) starts the gate scene (00019282) with Piper in it, and with the
	// gate's cell not loaded here the scene never plays on and never ends. Ours is then not our story's to keep, and the
	// friend whose companion she is would never see her here. Loaded, ours is near our player and the scene plays where
	// they are, so it stays ours.
	constexpr bool InOurScene(const Ours& a_ours)
	{
		return a_ours.inScene && a_ours.loaded;
	}

	// Whether ours is moved to where the owner's copy stands (a_owners, from the owner's state). a_player: where our
	// player is. a_ownerBeside: the owner's stand-in stands beside that spot (RemoteEdits::OwnerBeside).
	//
	// Our player stands outdoors in the owner's world, or in the interior the owner's copy is in, within BRING_IN_RANGE
	// of the owner's copy, so ours is never taken from a cell our player is in with it: talking to Preston inside the
	// museum, ours stays there. Nor is one moved that our game is using with us. Anything else outside the owner's
	// space, loaded or not, is moved: a companion that walked here with its player from a cell we have not loaded, or
	// a copy its own quest left in an interior.
	constexpr Why Decide(const Spot& a_owners, const Ours& a_ours, const Spot& a_player, bool a_ownerBeside)
	{
		if (a_ours.exists && a_ours.loaded && RemoteEdits::SameSpace(a_ours.at, a_owners)) {
			return Why::kHere;
		}
		// Our player is in the interior the owner's copy is in: a companion that followed its player through the door.
		const bool inItsInterior = a_owners.cell != 0 && a_player.cell == a_owners.cell;
		if (!inItsInterior) {
			if (a_owners.cell != 0 || a_owners.worldspace == 0) {
				return Why::kOwnerIndoors;
			}
			if (a_player.cell != 0 || a_player.worldspace != a_owners.worldspace) {
				return Why::kNotNearUs;
			}
		}
		const float dx = a_owners.x - a_player.x, dy = a_owners.y - a_player.y, dz = a_owners.z - a_player.z;
		if (!(dx * dx + dy * dy + dz * dz <= BRING_IN_RANGE * BRING_IN_RANGE)) {
			return Why::kNotNearUs;
		}
		if (!a_ours.exists || a_ours.off || a_ours.unusable) {
			return Why::kCannot;
		}
		if (a_ours.companion || InOurScene(a_ours) || a_ours.fightingUs || a_ours.talkingToUs || a_ours.holdsUs) {
			return Why::kBusy;
		}
		return a_ownerBeside ? Why::kMove : Why::kOwnerAway;
	}

	// What keeps ours with us when Decide says kBusy, for the log. The first of its reasons.
	constexpr const char* BusyWhy(const Ours& a_ours)
	{
		return a_ours.companion   ? "our companion" :
		       InOurScene(a_ours) ? "in a scene here" :
		       a_ours.fightingUs  ? "fighting our player" :
		       a_ours.talkingToUs ? "talking to our player" :
		       a_ours.holdsUs     ? "holding our player in a conversation or scene" :
		                            "nothing";
	}

	// Our copy as RetryBudget::Plan takes it, with a_why from Decide. off and unusable are the copy's own (unusable
	// also covers a character of our own story that is off here: NpcSync's CopyFor).
	constexpr RetryBudget::Copy CopyOf(const Ours& a_ours, Why a_why)
	{
		return {
			.exists = a_ours.exists,
			.off = a_ours.exists && a_ours.off,
			.unusable = a_ours.exists && a_ours.unusable,
			.here = a_why == Why::kHere,
			.movable = a_why == Why::kMove,
		};
	}

	// Whether ours runs its own AI here whoever runs it elsewhere: our companion follows us, and an NPC our player is
	// talking to, or one in the scene our player is in, has its lines and the scene to finish here. Mirrored, its AI is
	// off: the scene never ends, and the engine holds our player in it (no weapons, Pip-Boy or workshop) for as long as
	// another game runs it. A friend joining takes it over (a story mod's
	// opening scene, both players at it).
	constexpr bool StaysWithUs(const Ours& a_ours)
	{
		return a_ours.companion || a_ours.talkingToUs || a_ours.holdsUs;
	}

	// Why ours, loaded at a_ours, is not mirrored from the owner's latest state (at a_owners, a_age old) but runs its own
	// AI here, or that it is (kNo). For the log and `net status` (`fallbackWhy=`): a copy let go to its own AI walks its
	// own way, and is put back where the owner has it when it is mirrored again (`snapBacks=`), so which of these it
	// keeps happening for says whether the owner's game is stopping (kSilent: a menu, a load, a bad connection), its
	// copy moved far (kFar: a fast travel, a script), or the two games have the NPC in different places (kElsewhere).
	//
	// In an interior both copies are in the one cell, all of it loaded, so ours follows theirs however far apart they
	// stand: the puppet is put where their state says. Kept to MAX_FOLLOW_DISTANCE there, a copy whose owner's game had
	// the NPC across the cell was never mirrored, and stood where it was for as long as theirs stayed away. The host's game
	// restarting did that: it loaded a save, its raiders stood where the save had them, the joiner's copies stood where
	// the fight before had left them, and nothing moved them (outdoors that is the bring-over's case, NpcSync's
	// UpdateMirrors, beside the owner's stand-in).
	enum class Lost
	{
		kNo,         // it follows: in the same cell or world, heard from lately, and near (any distance in an interior)
		kElsewhere,  // the owner's copy is in another cell or world
		kSilent,     // no state for LOST_AFTER: the owner's game is paused, loading or gone
		kFar,        // outdoors, the owner's copy is more than MAX_FOLLOW_DISTANCE from ours
	};

	constexpr Lost LostWhy(const Spot& a_ours, const Spot& a_owners, std::chrono::steady_clock::duration a_age)
	{
		if (!RemoteEdits::SameSpace(a_ours, a_owners)) {
			return Lost::kElsewhere;
		}
		if (a_age > LOST_AFTER) {
			return Lost::kSilent;
		}
		if (a_ours.cell != 0) {
			return Lost::kNo;  // the same interior (SameSpace): all of it loaded
		}
		const float dx = a_ours.x - a_owners.x, dy = a_ours.y - a_owners.y, dz = a_ours.z - a_owners.z;
		return dx * dx + dy * dy + dz * dz <= MAX_FOLLOW_DISTANCE * MAX_FOLLOW_DISTANCE ? Lost::kNo : Lost::kFar;
	}

	// Whether ours, loaded at a_ours, is mirrored from the owner's latest state (at a_owners, a_age old): in the same
	// cell or world, heard from lately, and near. Otherwise it runs its own AI here (LostWhy says why).
	constexpr bool Follows(const Spot& a_ours, const Spot& a_owners, std::chrono::steady_clock::duration a_age)
	{
		return LostWhy(a_ours, a_owners, a_age) == Lost::kNo;
	}

	// What is done with a copy whose owner's game has gone silent (Lost::kSilent) while their status names a menu that
	// stops their game (PauseHandOff::Stopped: the Pip-Boy, the pause menu, a container, a terminal). Their world stands
	// still, so ours is held still where their last state put it, mirrored as before (kHold), rather than let go to its
	// own AI: let go, every settler near our player set off on a walk of its own after 3 s of the owner's Pip-Boy, and
	// jumped back to where the owner's game had it when the menu closed. The ones a friend's game can take on are handed
	// over by the owner's game after 5 s of the menu anyway (PauseHandOff); the ones it keeps (its companion, one it
	// fought lately, a spawn of its own) are held for as long as the menu stays open. A game in a menu still sends its
	// status every 2 s (Party's STATUS_INTERVAL), so the hold lasts while those keep coming and ends once none has come
	// for STATUS_STALE, which is how a game that hung in its menu shows. A left connection ends the mirror through the
	// server's release anyway. With no such status (a load, a bad connection), it is let go as before (kRelease).
	// The hold once ended after a minute whatever the status said. A companion then set off on its own AI while its
	// owner sat in the pause menu, and jumped back across the map when they came out (rig, 3161 units after 100 s).
	//
	// Not in a fight (a_inFight: our player hit it lately, it fights our player, or it is in combat here): a held copy
	// can't fight back, and an enemy standing still beside our player for as long as its owner reads the Pip-Boy is worse
	// than one that fights on its own AI here and jumps a little when the owner comes back. Our hits on it meanwhile are
	// dealt in the owner's game once it runs again, as any non-runner's are.
	constexpr std::chrono::steady_clock::duration STATUS_STALE = std::chrono::seconds{ 8 };  // 4 statuses missed, as TalkOwner::STALE

	// A held copy stays held this long after its owner's status stops naming the menu. The status ("menu closed") and
	// the NPC states are separate messages: when the status lands first, the copy is still silent for a moment while its
	// owner is no longer "stopped", and it was let go to its own AI only to be pulled back by the first state a moment
	// later. A copy never held (the menu closed before it went silent) is not held by the grace.
	constexpr std::chrono::steady_clock::duration RESUME_GRACE = std::chrono::seconds{ 2 };

	enum class Silent
	{
		kRelease,  // let go to its own AI (NpcSync's StopMirroring), as every other Lost reason is
		kHold,     // kept mirrored, still at the owner's last state
	};

	// a_sinceStopped: for a copy held now, the time since its owner was last seen stopped by a menu while it was held;
	// none for a copy not held. a_statusAge: the time since the owner's latest status came, whatever it said.
	constexpr Silent WhileSilent(bool a_ownerStopped, std::optional<std::chrono::steady_clock::duration> a_sinceStopped, bool a_inFight,
		std::chrono::steady_clock::duration a_statusAge)
	{
		const bool stopped = a_ownerStopped || (a_sinceStopped && *a_sinceStopped <= RESUME_GRACE);
		return stopped && !a_inFight && a_statusAge <= STATUS_STALE ? Silent::kHold : Silent::kRelease;
	}

	constexpr const char* LostName(Lost a_lost)
	{
		switch (a_lost) {
		case Lost::kElsewhere:
			return "elsewhere";
		case Lost::kSilent:
			return "silent";
		case Lost::kFar:
			return "far";
		default:
			return "follows";
		}
	}
}
