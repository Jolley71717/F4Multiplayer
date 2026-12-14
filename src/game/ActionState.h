#pragma once

#include <chrono>
#include <cstdint>

// States an actor's animation graph enters by one engine action and leaves by another, and that nothing on the wire
// set off on a stand-in: swimming.
//
// Swimming. The engine's graphs have no swim variable: the swim states (tread, forward, sprint, the dive) are a state
// machine entered by the action ActionSwimStart, whose idles pick the event by the actor's graph and weapon (a person's
// "g_SwimStart_MT" or "g_SwimStart", power armor's "..._PA", a dog's and a mirelurk king's "SwimStart"), and left by
// ActionSwimStop ("SwimStop"). The engine performs them as its own actor goes in and out of deep water (1.11.240: the
// water step of the actor's update, +C648A0 ID 2229751, calls the swim setter +CA5F90 ID 2230399, which sets or clears
// the move mode's bit 0x400 and, only when it changed, performs ActionSwimStart_DO or ActionSwimStop_DO with the action
// data Actor::PerformAction, +CD6C60 ID 2231177, builds). A stand-in has no AI and is put where its friend is: it got the
// friend's move mode (the swim bit with it, written straight into its state, so the setter never saw a change) and the
// swim flag, and nothing ever performed the action, so it walked, ran or stood in the water at swimming height. Now the
// stand-in, or the copy of an NPC another game runs, is asked to start as its owner's state says it swims and to stop
// as it no longer does.
//
// How the graph leaves the swim (read in the game's data and code, 1.11.240). No state machine transition takes
// "SwimStop". In MTBehavior.hkx the swim states' modifiers catch it. In the weapon-away swim (MTSwimState, and power
// armor's) a BSEventEveryNEventsModifier, swimStop_ForceGraphReevaluate_Mod, answers it with "ReevaluateGraphState". In
// the weapon-out swim (WPNSwimState) an hkbEventDrivenModifier, swimStop_EDM, sends "weaponDraw" and
// "ReevaluateGraphState" 0.01 s on. The engine's ReevaluateGraphStateHandler (+E00390 ID 2235379) then performs
// ActionInitializeGraphToBaseState (default object ActionInitializeToBaseState_DO), whose idles enter the base state, or
// the swim again at once (InitializeMTGraphInstantSwimming and the rest) when the condition IsSwimming holds. IsSwimming
// (+5A0A80 ID 2203863) is the actor's own move mode bit 0x400, which a stand-in has from its friend's state. A graph
// answers whether a transition took an event (+13213D0 ID 2256862 by way of +130EED0), so it answers "not taken" to
// every SwimStop, the engine's own actors' included. The engine performs the stop once and asks nothing again, and so
// does Track. A transition takes the start (g_SwimStart_MT and the rest, in MTBehavior), so its answer counts.
//
// The state cannot be read back from a graph, so what was asked is kept (Track). An enter the graph refuses (busy with
// a draw, a landing, a get-up) is asked again every RETRY, MAX_TRIES times, and then let be until the wanted state
// changes. A leave is asked once. A graph built anew or put back in its base state (Reset) is asked again whatever was
// asked before. Kept free of the game so it can be tested.
namespace ActionState
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	// ActorState's move mode bit the engine sets while an actor swims (ActorState::IsSwimming, and the condition IsSwimming).
	inline constexpr std::uint16_t MOVE_SWIMMING = 0x400;

	// Fallout4.esm's actions (AACT).
	inline constexpr std::uint32_t SWIM_START = 0x0014DB5D;   // ActionSwimStart
	inline constexpr std::uint32_t SWIM_STOP = 0x0014DB5E;    // ActionSwimStop

	inline constexpr auto         RETRY = 500ms;
	inline constexpr std::uint8_t MAX_TRIES = 6;

	enum class Ask : std::uint8_t
	{
		kNothing,
		kEnter,
		kLeave,
	};

	struct Track
	{
		bool              in = false;     // the graph is taken to be in the state: it took the enter, or the tries ran out (a leave asked: out)
		bool              fresh = true;   // nothing was asked of this graph yet
		bool              want = false;   // what the tries are for
		std::uint8_t      tries = 0;      // asks for it so far
		Clock::time_point next{};         // no ask before then
		std::uint32_t     asks = 0;       // dev: every enter and leave asked
		std::uint32_t     taken = 0;      // dev: ... of them, taken by the graph
		std::uint32_t     giveUps = 0;    // dev: wanted states let be after MAX_TRIES refusals
	};

	// The graph was built anew or put back in its base state: what it was told before is nothing to it.
	constexpr void Reset(Track& a_track)
	{
		a_track.fresh = true;
		a_track.tries = 0;
		a_track.next = {};
	}

	// What to ask of the graph now. a_want: its owner is in the state. Answer() says how the ask went.
	constexpr Ask Next(Track& a_track, bool a_want, Clock::time_point a_now)
	{
		if (a_track.fresh) {
			a_track.fresh = false;
			a_track.want = a_want;
			a_track.tries = 0;
			if (a_want) {
				a_track.in = false;  // entered anew
			}
			// Not wanted: left only if it was in before. A graph in its base state does nothing with the stop, which costs
			// nothing, and one that was never rebuilt (a hold released) leaves the state it still was in.
		} else if (a_track.want != a_want) {
			// The gap to the last ask stays: an owner at the water's edge, in and out by the frame, asks twice a second.
			a_track.want = a_want;
			a_track.tries = 0;
		}
		if (a_track.in == a_want || a_now < a_track.next) {
			return Ask::kNothing;
		}
		if (a_track.tries >= MAX_TRIES) {
			a_track.in = a_want;
			++a_track.giveUps;
			return Ask::kNothing;
		}
		++a_track.tries;
		++a_track.asks;
		a_track.next = a_now + RETRY;
		if (!a_want) {
			// Asked once, as the engine does. The graph's answer says nothing (the swim's modifiers take the stop, no
			// transition does), so it is taken to be out now.
			a_track.in = false;
			return Ask::kLeave;
		}
		return Ask::kEnter;
	}

	// How the ask Next() returned went: whether the graph took it. Only an enter's answer changes what is kept.
	constexpr void Answer(Track& a_track, bool a_taken)
	{
		if (a_taken) {
			a_track.in = a_track.want;
			++a_track.taken;
		}
	}

	// Whether an actor's state on the wire says it swims: a player's state carries the flag (Protocol::kSwimming) and the
	// move mode, an NPC's only the move mode.
	constexpr bool Swims(bool a_swimFlag, std::uint16_t a_moveMode)
	{
		return a_swimFlag || (a_moveMode & MOVE_SWIMMING) != 0;
	}

	// The event the swim start's idles would pick, sent bare when the action itself is not taken (a graph the idles'
	// conditions miss): by its graph, and for a person by its weapon.
	constexpr const char* SwimStartEvent(bool a_person, bool a_powerArmor, bool a_weaponOut)
	{
		if (!a_person) {
			return "SwimStart";
		}
		if (a_powerArmor) {
			return a_weaponOut ? "g_SwimStart_PA" : "g_SwimStart_MT_PA";
		}
		return a_weaponOut ? "g_SwimStart" : "g_SwimStart_MT";
	}

	// The stop is only ever performed as the action, never sent bare. The action's idle sends "SwimStop" itself, and a
	// second one would have the swim's modifiers ask for a second reevaluation.
}
