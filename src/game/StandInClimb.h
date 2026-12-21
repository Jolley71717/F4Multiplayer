#pragma once

#include "game/ArmorFrames.h"

#include <chrono>
#include <cstdint>
#include <optional>

// A friend's stand-in climbing into its power armor frame and out of it as they do, with the game's own animations
// (Equipment::ClimbSetUp and the rest), instead of being switched at once (ArmorFrames). Kept free of the game so it can
// be tested.
// In: their status says they are in power armor from the moment they begin to climb in (+989C00, ID 2219441, makes the
// ExtraPowerArmor the status is read from), so the stand-in begins a moment after them. It needs a frame standing where
// theirs does: ours of it, or the copy we keep of the one they left.
// Out: their status says they climb out as the exit begins (PlayerStatus::leavingArmor). "Out of power armor" itself comes
// only once their game has let go of the frame, seconds later.
// Whatever keeps a climb from starting, or stops it, leaves the stand-in to the switch at once, as before: never shown in
// the wrong clothes for want of an animation.
namespace StandInClimb
{
	using Duration = ArmorFrames::Duration;

	enum class Phase
	{
		kNone,    // no climb: ArmorFrames has the stand-in
		kWanted,  // they have just begun to get in: which frame, and where it stands, is looked for
		kFrame,   // the frame it climbs into is there: its 3D and their being at it are waited for
		kEntry,   // set up for that frame: put at the entry point, then started, again until it sits
		kIn,      // climbing in
		kOut,     // climbing out
	};

	// How long each may take. The frame they climb into is told within a status or two (Party's STATUS_MIN_GAP), and one
	// their game made is shared as they begin to get in (FrameShare::SharesMade): the scan, the server's grant and our copy
	// of it take the better part of a second. Their own climb takes about eight; later than this it is hardly worth one.
	constexpr auto WANTED_LIMIT = std::chrono::milliseconds(2000);
	// With the frame there but none of its pieces known, they are waited for this long: their gear names them as they begin
	// to get in (Equipment::AddEnteredPieces). Never told (a bare frame, an older version), it climbs into it as it is.
	constexpr auto PIECES_WAIT = std::chrono::milliseconds(500);
	// Climbed in, what the stand-in has on (the pieces of the frame) is left alone until their gear tells what they wear in
	// theirs, for at most this long: told a moment late, it was stripped to the bare frame for a second (DressWaits).
	constexpr auto DRESS_WAIT = std::chrono::milliseconds(3000);
	constexpr auto FRAME_LIMIT = std::chrono::milliseconds(2000);
	constexpr auto ENTRY_LIMIT = std::chrono::milliseconds(2500);
	constexpr auto IN_LIMIT = std::chrono::seconds(12);
	// The exit's own last resort (ClimbFrame's StopInteractingQuick) comes 10 s after it is seated in the frame.
	constexpr auto OUT_LIMIT = std::chrono::seconds(20);
	// They walk up to their frame as the game starts the climb: the stand-in follows them there, for at most this long.
	constexpr auto  WALK_UP = std::chrono::milliseconds(700);
	constexpr float AT_FRAME = 110.0f;
	// The set-up puts it at the entry point and asks for the furniture start in the same frame (kSetUp, AskStart). Asked again
	// until it sits: once it is at the entry point, or this long after the set-up.
	constexpr auto  SETTLE = std::chrono::milliseconds(300);
	constexpr float AT_ENTRY = 8.0f;
	constexpr auto  START_EVERY = std::chrono::milliseconds(100);  // the furniture start is asked again until it sits
	// The frame is theirs only where they are: further off, another one of its kind.
	constexpr float NEAR_FRAME = 200.0f;
	// Further off than this from our player, nobody sees it climb.
	constexpr float SEEN = 4000.0f;
	// The stand-in is held while it climbs. Its friend this far from it has gone on (a travel, a load): the climb ends.
	constexpr float GONE = 600.0f;

	// Whether they have just begun to get in, as their statuses tell: only after one that said they were out of it. A friend
	// first heard of in their armor is in it already.
	constexpr bool Began(bool a_heardOut, bool a_wasOn, bool a_on)
	{
		return a_heardOut && !a_wasOn && a_on;
	}

	// What a climb needs of the stand-in, either way.
	struct Able
	{
		bool  standing = false;  // its 3D in, its process high, not dead, not down, not held in a talk
		bool  seated = false;    // in furniture, or held for it
		bool  downed = false;    // they are down
		bool  other = false;     // another stand-in climbs: one is watched at a time (Equipment's ClimbWatch)
		float seenFrom = 0.0f;   // from our player
	};

	constexpr bool Can(const Able& a_able)
	{
		return a_able.standing && !a_able.seated && !a_able.downed && !a_able.other && a_able.seenFrom <= SEEN;
	}

	struct Facts
	{
		Phase    phase = Phase::kNone;
		Duration since{};              // in this phase
		bool     able = false;         // Can
		bool     settled = false;      // kNone, kFrame: no item work on it just now (Equipment::ReadyForItems), which is waited for: a change of
		                               // clothes that came with the news that they get in is over in a moment
		bool     on = false;           // they are in power armor, by their status
		bool     leaving = false;      // they climb out of it now, by their status
		float    apart = 0.0f;         // the stand-in from where they are
		bool     frame = false;        // kWanted: a frame it can climb into stands where they are; kFrame, kEntry: still there
		bool     pieces = false;       // kWanted: the pieces in it are known
		bool     loaded = false;       // its 3D is in
		float    friendAt = 0.0f;      // they are this far from it
		float    entryAway = 0.0f;     // kEntry: the stand-in from the entry point
		bool     sits = false;         // kEntry: the furniture start took (Took)
		bool     in = false;           // the engine has the stand-in in power armor
		bool     ready = false;        // kNone: in its frame, settled on the power armor skeleton (a climb out may begin)
		bool     running = false;      // kIn, kOut: it is still held for the furniture
		bool     ownSkeleton = false;  // kOut: its 3D is in, on its own skeleton again
	};

	enum class Do
	{
		kNothing,
		kPickFrame,  // kWanted: the frame is there: take it (kFrame)
		kSetUp,      // kFrame: set up for it, put at the entry point, the furniture start asked at once (kEntry)
		kStart,      // kEntry: ask for the furniture start again (AskStart)
		kClimbing,   // kEntry: it sits (kIn)
		kBeginOut,   // kNone: the climb out begins (kOut)
		kDoneIn,     // in its frame: ArmorFrames has it again
		kDoneOut,    // out of it
		kDrop,       // no climb this time, the stand-in still on its feet: switched at once
		kReplace,    // stopped halfway: the stand-in is placed afresh, and that one is switched at once
	};

	constexpr Do Next(const Facts& a_facts)
	{
		const bool gone = a_facts.apart > GONE;
		switch (a_facts.phase) {
		case Phase::kNone:
			return a_facts.on && a_facts.leaving && a_facts.in && a_facts.ready && a_facts.able && a_facts.settled && !gone ? Do::kBeginOut : Do::kNothing;
		case Phase::kWanted:
			if (!a_facts.on || a_facts.leaving || !a_facts.able || a_facts.in || gone || a_facts.since > WANTED_LIMIT) {
				return Do::kDrop;
			}
			return a_facts.frame && (a_facts.pieces || a_facts.since >= PIECES_WAIT) ? Do::kPickFrame : Do::kNothing;
		case Phase::kFrame:
			if (!a_facts.on || a_facts.leaving || !a_facts.able || a_facts.in || gone || !a_facts.frame || a_facts.since > FRAME_LIMIT) {
				return Do::kDrop;
			}
			return a_facts.loaded && a_facts.settled && (a_facts.friendAt <= AT_FRAME || a_facts.since >= WALK_UP) ? Do::kSetUp : Do::kNothing;
		case Phase::kEntry:
			if (a_facts.sits || a_facts.in) {
				return Do::kClimbing;
			}
			if (!a_facts.frame || gone || a_facts.since > ENTRY_LIMIT) {
				return Do::kDrop;
			}
			return a_facts.entryAway <= AT_ENTRY || a_facts.since >= SETTLE ? Do::kStart : Do::kNothing;
		case Phase::kIn:
			// Let go inside its frame, however it got there: a way in that broke off is switched in by ClimbFrame.
			if (a_facts.in && !a_facts.running) {
				return Do::kDoneIn;
			}
			return !a_facts.running || gone || a_facts.since > IN_LIMIT ? Do::kReplace : Do::kNothing;
		case Phase::kOut:
			if (!a_facts.in && !a_facts.running) {
				return a_facts.ownSkeleton ? Do::kDoneOut : a_facts.since > OUT_LIMIT ? Do::kReplace : Do::kNothing;
			}
			return gone || a_facts.since > OUT_LIMIT ? Do::kReplace : Do::kNothing;
		}
		return Do::kNothing;
	}

	// Whether the furniture start took: the entry idle plays (sit state 2 on). State 1 alone is only wanting to sit. The start
	// (+D34950, ID 2232356) sets 1 and marks the frame taken, then plays the idle and sets 2 in the same call, but only once the
	// furniture's animation subgraph is in (+E13A60, ID 2236385; the same call asked for it) and the idle can start (+D4BAB0, ID
	// 2232660: not while a weapon goes on). Else it returns with 1, and called again in 1 (or 5, a bed's) it goes on from there.
	// Taken for the climb itself, a 1 was never asked again: the stand-in stood by its frame for 12 s (0.33.0-rc1's gate, a
	// friend with a grenade just equipped).
	constexpr bool Took(std::int32_t a_sitState)
	{
		return a_sitState >= 2 && a_sitState != 5;
	}

	// Whether the furniture start is asked now: at the set-up itself (a_asked false), then every START_EVERY until it sits.
	// Never a frame after the set-up: put at its entry point with nothing more to do, the stand-in was told to stand there
	// (Puppets drives one at rest to its idle) and was seen upright for a frame or two before the entry idle took it, while
	// its friend went straight from their walk into theirs. The engine's furniture start (+D34950, ID 2232356, through
	// +D4BAB0, ID 2232660) plays the entry from where the actor stands, or puts it at the marker's point itself.
	constexpr bool AskStart(bool a_asked, Duration a_sinceAsked)
	{
		return !a_asked || a_sinceAsked >= START_EVERY;
	}

	// The stand-in is the climb's: nothing else dresses it, switches it, seats it, lays it down or replaces it meanwhile.
	constexpr bool Busy(Phase a_phase)
	{
		return a_phase != Phase::kNone;
	}

	// Our own frame where theirs stands, and the copy of the one they left, are kept as they are: until the frame it climbs
	// into is drawn (two suits, or none, stood there otherwise), and while the one it climbs out of stands there itself.
	constexpr bool KeepsOthers(Phase a_phase)
	{
		return a_phase == Phase::kWanted || a_phase == Phase::kFrame || a_phase == Phase::kOut;
	}

	// Our copy of the frame they climb into, one their game made (Spawns), stands in the same spot as the one the stand-in
	// climbs into until their game takes it back, as they are in: hidden from the moment the other is drawn (a_drawn, its 3D
	// in), or two suits stand in one, the closed one's plates through the open one's.
	constexpr bool CoversShared(Phase a_phase, bool a_drawn)
	{
		return a_phase == Phase::kEntry || a_phase == Phase::kIn || (a_phase == Phase::kFrame && a_drawn);
	}

	// Whether what a stand-in that climbed in wears is left alone for now (DRESS_WAIT). a_told: their gear names the frame
	// item, which the engine puts on them only once they are in theirs, with the pieces.
	constexpr bool DressWaits(bool a_climbedIn, bool a_told, Duration a_since)
	{
		return a_climbedIn && !a_told && a_since < DRESS_WAIT;
	}

	// Whether the stand-in should be in a frame, once it has climbed out (a_out) ahead of their status: they are still "in
	// power armor" there until their own exit is over, and it went straight back in.
	constexpr bool Worn(bool a_on, bool a_out)
	{
		return a_on && !a_out;
	}

	// That ends as their status says they are out, or in it and not leaving: they got in again.
	constexpr bool StillOut(bool a_out, bool a_on, bool a_leaving)
	{
		return a_out && a_on && a_leaving;
	}
}
