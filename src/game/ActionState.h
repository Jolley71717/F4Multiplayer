#pragma once

#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <string_view>
#include <utility>

// States an actor's animation graph enters by one engine action and leaves by another, and that nothing on the wire
// set off on a stand-in: swimming, and drinking from water (a sink, a pump, a fountain, open water).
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
// Drinking. A drink from water is a looping activate: its idles hang under ActionActivateLoopingBegin ("g_drinkStart",
// or "swimDrinkStart" for a swimmer) and ActionActivateLoopingEnd ("drinkEnd"), the game's default objects 375 and 376,
// which the activate key's handler performs as the key goes down and up (Drinking, below). Each sip is the graph's
// "LoopingActivate" event, whose handler (+E00360, ID 2235378) has the player activate the water again. Nothing told
// the other games. Now the drinker's game hears the drink start from its own graph's tags (DrinkOf), and its end from
// the key's handler letting go of the activator (Tick). It says so (Protocol::ShotAction::kDrinkStart, again every RENEW
// while it lasts, and kDrinkStop), and the stand-in performs the same two actions. The say is not reliable (a shot's
// channel): a stand-in drinks for HOLD after the last start it heard, so a lost stop ends by itself and a lost start is
// made up by the next.
//
// Neither state can be read back from a graph, so what was asked is kept (Track). An enter the graph refuses (busy with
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
	inline constexpr std::uint32_t DRINK_START = 0x0002AE5D;  // ActionActivateLoopingBegin
	inline constexpr std::uint32_t DRINK_STOP = 0x0002AE5C;   // ActionActivateLoopingEnd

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
			// Asked once, as the engine does (the swim's setter, and the activate key's release for a drink). The graph's answer
			// says nothing of the swim (its modifiers take the stop, no transition does), so it is taken to be out now.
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

	// The swim's stop is only ever performed as the action, never sent bare. The action's idle sends "SwimStop" itself, and
	// a second one would have the swim's modifiers ask for a second reevaluation.

	// The same for a drink: a swimmer's is its own.
	constexpr const char* DrinkStartEvent(bool a_swims)
	{
		return a_swims ? "swimDrinkStart" : "g_drinkStart";
	}

	inline constexpr const char* DRINK_STOP_EVENT = "drinkEnd";

	// --- Drinking, on the drinker's side -------------------------------------------------------------------------------

	inline constexpr auto RENEW = 1s;       // a drink that lasts is said again this often
	inline constexpr auto HOLD = 2500ms;    // a stand-in drinks this long after the last start it heard: two may be lost
	inline constexpr auto UNHEARD = 30s;    // a drink whose graph said nothing for this long is taken to be over

	// What a tag our player's graph announces says about a drink.
	enum class Drink : std::uint8_t
	{
		kNone,
		kBegin,  // the drink starts, or goes round again
		kSip,    // the graph's LoopingActivate: it keeps a drink going, and starts one only while the key holds the water
		kEnd,
	};

	constexpr Drink DrinkOf(std::string_view a_tag)
	{
		for (const std::string_view begin : { "g_drinkStart", "drinkStart", "swimDrinkStart", "g_drinkFountainStart" }) {
			if (a_tag == begin) {
				return Drink::kBegin;
			}
		}
		if (a_tag == "LoopingActivate") {
			return Drink::kSip;
		}
		return a_tag == "drinkEnd" ? Drink::kEnd : Drink::kNone;
	}

	// Why our player's drink was taken to be over.
	enum class Ended : std::uint8_t
	{
		kNot,
		kLetGo,   // the activate key was let go: the looping activate's ref was cleared (below)
		kWalked,  // they walk
		kQuiet,   // its graph said nothing of it for UNHEARD
		kTag,     // its graph said drinkEnd
	};

	// Our own player's drink, as its graph told it, and as the activate key holds it.
	//
	// The end. The rig found that the graph never announces "drinkEnd" on the drinker's own game: a stand-in drank on until
	// UNHEARD ran out. The key's own handler ends it (1.11.240: ActivateHandler's button slot, +DDF390 ID 2234876). On a
	// press at a looping activator it performs default object 375 (ActionActivateLoopingBegin) by PlayerControls_DoAction
	// (+DDA940, ID 2234796) and keeps the activator's handle in PlayerCharacter::loopingActivateRef (+0xA5C). On the
	// release it performs 376 (ActionActivateLoopingEnd) and clears the handle. In play nothing else writes it (a load,
	// +D65BD0 ID 2233029, puts back what the save held, and the constructor, +D52870 ID 2232883, clears it). Each sip
	// (LoopingActivateHandler, +E00360 ID 2235378, by +D69AA0 ID 2233038) activates that handle's ref again. So a drink is
	// over once the handle, seen set during it, is clear again.
	//
	// A late sip. The rig saw a LoopingActivate come 380 ms after the release, with the handle already clear, and a drink
	// begun by it lasted until UNHEARD. The event is the graph's own. The release only performs 376 and clears the handle
	// (nothing in the code stops the graph's sips), so the loop can still reach a sip as the graph leaves it. The engine's
	// own handler expects a sip with no drink held: with the handle clear, +D69AA0 activates the furniture the player
	// sits in (+CDD170, ID 2231240) or else what the crosshair picks (+9942B0, ID 2219544), not the water held. So a sip is
	// no drink of its own. It keeps one going, and it starts one only while the handle is set. The begin tags start a
	// drink as before: the press performs 375 before it keeps the handle, so the first of them may find it clear.
	struct Drinking
	{
		bool              on = false;
		bool              held = false;  // the looping activate's ref was seen set during this drink
		Ended             ended = Ended::kNot;
		Clock::time_point heard{};       // when its graph last said it drinks
		Clock::time_point sent{};        // when the start was last sent
	};

	enum class Say : std::uint8_t
	{
		kNothing,
		kStart,  // the drink starts
		kRenew,  // it lasts: the start is said again
		kStop,   // it is over (Drinking::ended says why)
	};

	constexpr Say Stop(Drinking& a_drinking, Ended a_why)
	{
		a_drinking.on = false;
		a_drinking.held = false;
		a_drinking.ended = a_why;
		return Say::kStop;
	}

	// A tag of our player's graph came. a_looping: PlayerCharacter::loopingActivateRef is set now (Tick).
	constexpr Say Heard(Drinking& a_drinking, Drink a_tag, bool a_looping, Clock::time_point a_now)
	{
		switch (a_tag) {
		case Drink::kSip:
			if (!a_drinking.on && !a_looping) {
				return Say::kNothing;  // a late sip, after the key let go: no drink (above)
			}
			[[fallthrough]];
		case Drink::kBegin: {
			const bool was = std::exchange(a_drinking.on, true);
			a_drinking.heard = a_now;
			if (!was) {
				a_drinking.held = a_looping;
				a_drinking.ended = Ended::kNot;
				a_drinking.sent = a_now;
				return Say::kStart;
			}
			a_drinking.held = a_drinking.held || a_looping;
			if (a_now - a_drinking.sent >= RENEW) {
				a_drinking.sent = a_now;
				return Say::kRenew;
			}
			return Say::kNothing;
		}
		case Drink::kEnd:
			return a_drinking.on ? Stop(a_drinking, Ended::kTag) : Say::kNothing;
		default:
			return Say::kNothing;
		}
	}

	// Each frame. a_moving: our player walks, which no drink survives. a_looping: PlayerCharacter::loopingActivateRef is
	// set, the activate key held on a looping activator. Its clearing ends the drink only once it was seen set in it: the
	// graph's first tag may come before the handler keeps the handle.
	constexpr Say Tick(Drinking& a_drinking, bool a_moving, bool a_looping, Clock::time_point a_now)
	{
		if (!a_drinking.on) {
			return Say::kNothing;
		}
		if (a_looping) {
			a_drinking.held = true;
		}
		if (a_drinking.held && !a_looping) {
			return Stop(a_drinking, Ended::kLetGo);
		}
		if (a_moving) {
			return Stop(a_drinking, Ended::kWalked);
		}
		if (a_now - a_drinking.heard >= UNHEARD) {
			return Stop(a_drinking, Ended::kQuiet);
		}
		if (a_now - a_drinking.sent >= RENEW) {
			a_drinking.sent = a_now;
			return Say::kRenew;
		}
		return Say::kNothing;
	}

	constexpr const char* EndedName(Ended a_why)
	{
		switch (a_why) {
		case Ended::kLetGo:
			return "the activate key was let go";
		case Ended::kWalked:
			return "they walk";
		case Ended::kQuiet:
			return "their graph went quiet";
		case Ended::kTag:
			return "their graph said drinkEnd";
		default:
			return "";
		}
	}

	// --- Drinking, on the stand-in's side ------------------------------------------------------------------------------

	// Whether a stand-in told to drink until a_until still does: not once it walks or is in the air (its friend's drink
	// is over, whatever was heard).
	constexpr bool Drinks(Clock::time_point a_until, bool a_moving, bool a_inAir, Clock::time_point a_now)
	{
		return a_now < a_until && !a_moving && !a_inAir;
	}
}
