#pragma once

#include <cstdint>

// A friend's stand-in kept out of the engine's actor fade (game/RemotePlayers.cpp, KeepShown). Kept free of the game so it can
// be tested.
//
// A live session (a joiner, 3 players): the host's bot came to us with the party teleport and for 13 minutes its stand-in stood
// 327 units from us with its 3D at fade 0. Asking the engine to build its 3D again, placing it again, placing it plain and ten
// fresh stand-ins in all changed nothing: each started at fade 0 and stayed there. What the engine does (Fallout 4 1.11.240):
//   - An actor is drawn at its 3D root's fadeAmount (NiAVObject +0x118). For an actor other than the player only Actor::SetAlpha
//     (+CDE010, ID 2231255, vtable 0xFC) writes it, called from Actor::UpdateAlpha (+CDDEA0, ID 2231254, vtable 0xFB) with the
//     high process's fadeAlpha (HighProcessData +0x224), times 1 less its invisibility, times its script alpha
//     (MiddleHighProcessData +0x448, Actor.SetAlpha). Both do nothing unless its process is high (AIProcess +0xDF is 0: +CA6AA0,
//     ID 2230417); SetAlpha keeps what it wrote at HighProcessData +0x374.
//   - The fade's state (HighProcessData +0x220: normal, in, out, teleport in, teleport out, out to disable, out to delete) moves
//     only in AIProcess::UpdateFade (+D0AF70, ID 2231941): in and teleport in raise fadeAlpha by the frame's time over the actor
//     fade seconds until it is 1 and the state normal; out lowers it to 0 and stays there until something starts a fade in.
//     UpdateFade runs from the actor's per-frame update (vtable 0xD4, +C67670, ID 2229768, called by the per-actor job +DB4170,
//     ID 2234082) and only while its process is high.
//   - A high actor's 3D coming in (+C85560, ID 2230041) starts a fade in from 0 (+D0ADD0, ID 2231937) and applies it: every fresh
//     stand-in starts at fade 0 and is shown only as UpdateFade raises it. A fade out is started by an actor's AI reaching a load
//     door (+C9FAF0, ID 2230332), a door's teleport (+469410), Actor::FadeOut (+C81F70, ID 2230007), or a 3D coming in a cell
//     with form flag 0x10 (+C85560, which +C67670 fades back in on a timer); a fade in by Enable, Resurrect (+C62210, ID 2229722)
//     and Actor::FadeIn (+C81F40, ID 2230006).
//   - The engine ends a fade at once with +D0B410 (ID 2231944): fadeAlpha 1, state normal, then UpdateAlpha (the movement
//     messages' handlers +C9EB80, +C9FC20 and +CB4270 end the door fade so).
// So a stand-in at fade 0 that stays there is one whose UpdateFade does not raise it: held in a fade out, or its fade in not
// stepped, or its process not high (where nothing writes its 3D's fade at all). A fresh stand-in or a rebuilt 3D starts the
// same fade in again, so placing it again cannot mend it (and placing a faded stand-in again is what preceded a crash on a job
// thread walking a freed 3D). A stand-in is drawn where its friend is: no fade of the engine's is ours to show on it. So every
// frame a stand-in's fade is ended the engine's own way (Act::kEnd), and one whose process is not high, near us with its 3D
// faded, has its 3D's fade set to 1 (Act::kRoot), which is all SetAlpha would do; one high, normal at 1 with its 3D still
// faded near us, has UpdateAlpha applied (Act::kApply, once a spell: Applied) unless an invisibility or a script's alpha makes
// it see-through. The
// fades out to disable or delete are the engine's way of taking an actor away and are left alone, as is a teleport out with a
// door waiting on it (its door's teleport comes as it ends) and a stand-in with no 3D, disabled or marked for deletion.
namespace StandInFade
{
	// HighProcessData::FADE_STATE (+0x220).
	enum class State : std::uint32_t
	{
		kNormal = 0,
		kIn = 1,
		kOut = 2,
		kTeleportIn = 3,
		kTeleportOut = 4,
		kOutDisable = 5,
		kOutDelete = 6,
	};

	// A fade of the engine's 3D this near us is mended when its process is not high (RemotePlayers' StandInDraw::FADE_NEAR):
	// further off, a 3D's fade is not looked at.
	constexpr float NEAR = 800.0f;

	// What the game says of a stand-in this frame.
	struct Facts
	{
		bool          has3D = false;
		bool          gone = false;     // disabled or marked for deletion
		bool          process = false;  // it has an AI process
		bool          high = false;     // ... a high one (processLevel 0): the engine's fade runs for it
		std::uint32_t state = 0;        // ... its fade's state (State), when high
		float         alpha = 1.0f;     // ... its fadeAlpha, when high
		bool          door = false;     // ... a door's teleport is waiting on its fade (HighProcessData +0x228, teleportFadeRef)
		float         invisibility = 0.0f;  // its Invisibility actor value (Actor::UpdateAlpha's second factor)
		float         scriptAlpha = 1.0f;   // its script alpha (MiddleHighProcessData +0x448, Actor.SetAlpha)
		float         root = 1.0f;      // its 3D root's fadeAmount
		float         away = 0.0f;      // how far it is from us
	};

	enum class Act
	{
		kNone,
		kEnd,   // the engine's fade ended the engine's way (+D0B410)
		kRoot,  // not high: its 3D's fade set to 1
		kApply, // high, its fade normal at 1, its 3D still faded: Actor::UpdateAlpha (vtable 0xFB) applies it
	};

	constexpr Act Decide(const Facts& a_facts)
	{
		if (!a_facts.has3D || a_facts.gone || !a_facts.process) {
			return Act::kNone;
		}
		if (a_facts.high) {
			switch (static_cast<State>(a_facts.state)) {
			case State::kIn:
			case State::kOut:
			case State::kTeleportIn:
				return Act::kEnd;
			case State::kTeleportOut:
				// With a door waiting on it, UpdateFade moves the actor through that door as the fade ends (+D0AF70 reads and
				// clears +0x228): ended here, the door's teleport would never come. Left to the engine.
				return a_facts.door ? Act::kNone : Act::kEnd;
			case State::kNormal:
				// UpdateFade sets a normal fade below 1 back to 1 itself, when it runs: ended here when it does not.
				if (!(a_facts.alpha >= 1.0f)) {
					return Act::kEnd;
				}
				// At 1 with its 3D still faded near us: what UpdateAlpha would write was never applied. Applied, unless
				// something of the game's own makes it see-through (an invisibility, a script's alpha).
				return a_facts.away <= NEAR && !(a_facts.root >= 1.0f) && !(a_facts.invisibility > 0.0f) && a_facts.scriptAlpha >= 1.0f ? Act::kApply : Act::kNone;
			default:
				return Act::kNone;  // out to disable or delete, or a state the engine has no name for
			}
		}
		return a_facts.away <= NEAR && !(a_facts.root >= 1.0f) ? Act::kRoot : Act::kNone;
	}

	// One stand-in's Act::kApply, kept from frame to frame. UpdateAlpha writes the same value each time, so one whose 3D it
	// left faded would be applied every frame: it is applied once a spell. The spell ends at the first frame that wants no
	// apply: its 3D reached 1, it left NEAR, its fade moved (a state other than normal, or below 1), it went see-through, or it
	// lost its 3D (a rebuilt or fresh 3D is applied afresh).
	struct Applied
	{
		bool on = false;  // applied in this spell
	};

	// Whether a_act is carried out this frame (only kApply is held to once a spell); counts a spell, not a frame.
	constexpr bool Carry(Applied& a_applied, Act a_act)
	{
		if (a_act != Act::kApply) {
			a_applied.on = false;
			return a_act != Act::kNone;
		}
		if (a_applied.on) {
			return false;
		}
		a_applied.on = true;
		return true;
	}

	constexpr const char* Name(std::uint32_t a_state)
	{
		switch (static_cast<State>(a_state)) {
		case State::kNormal:
			return "normal";
		case State::kIn:
			return "in";
		case State::kOut:
			return "out";
		case State::kTeleportIn:
			return "teleport in";
		case State::kTeleportOut:
			return "teleport out";
		case State::kOutDisable:
			return "out to disable";
		case State::kOutDelete:
			return "out to delete";
		}
		return "?";
	}
}
