#pragma once

#include <chrono>
#include <cstdint>

// Whether a puppet's animation graph is told to start or stop moving. With its AI off nothing else tells
// it, and what we last told it is not always what it does: a stop sent mid-jump, mid-landing or
// mid-stagger is refused (only a locomotion state takes "moveStop"), and a graph back from a jump, a
// stagger, sneaking or a weapon change starts again in idle or locomotion by iSyncIdleLocomotion, which
// nothing kept for an actor with no AI. A friend's stand-in then walked on the spot while they stood
// still (the walk plays at WalkSpeedMult whatever Speed says, and its root motion pulled it off its spot
// every frame), and no stop was ever sent again. So while nothing changes, the graph is told again every
// RESYNC; a graph that agrees refuses it (standing takes only "moveStart", moving only "moveStop").
// Kept free of the game so it can be tested.
namespace MoveSync
{
	using Clock = std::chrono::steady_clock;

	// Locomotion starts above START and stops below STOP (units/second).
	constexpr float START = 25.0f;
	constexpr float STOP = 10.0f;
	// While a puppet keeps moving or standing, its graph is told so again this often.
	constexpr auto RESYNC = std::chrono::milliseconds(500);
	// After a set-off the graph refused, how long the refusal is tested with a stop on every frame rather than every RESYNC
	// (Drive's set-off check). A human graph standing in its weapon-drawn relaxed idle (the idle flavour's RelaxedStateStart,
	// a couple of seconds after it stopped with its weapon out) refuses "moveStart", yet acts on it: a modifier there catches
	// it and raises ExitOnMoveStart, and the graph enters its Run on its next update, some 30 ms later (the rig's legsprobe,
	// 2026-11-29, on every take that set off from it). Held to be standing, the puppet was fed Speed 0 and no gait, and its way
	// was not told (Puppets: only while it moves), so a friend backing away was drawn in the forward Run for whatever was
	// left of the RESYNC, 0.2 to 0.45 s, until the resync's stop found it moving (public issue #711). A graph that refused
	// for good (mid-jump, held by an idle) refuses the stops too, which changes nothing.
	constexpr auto SET_OFF_CHECK = std::chrono::milliseconds(250);

	enum class Event
	{
		kStart,        // set off from standing: "moveStart" (and, sneaking, "moveStartAnimated": Names)
		kStop,         // "moveStop"
		kStillMoving,  // a moving graph told again that it moves (RESYNC): "moveStart"
	};

	// Whether the event asks the graph to move (a start, or a moving graph told again).
	constexpr bool Starts(Event a_event)
	{
		return a_event != Event::kStop;
	}

	// The graph's own events for one of Drive's, sent in order; the event counts as taken if one of them is. A humanoid
	// sneaking with its weapon away (MTBehavior's MTSneakIdleLocomotion_SM) sets off from its sneak idle only on
	// "moveStartAnimated", the event the engine's ActionMoveStart sends for such an actor (its idle MTSneakMoveStart):
	// the sneak idle's "moveStart" is held by a condition that never holds ("iSyncIdleLocomotion=18"), so a friend who
	// sneaked and moved slid along in the sneak idle pose. Its weapon drawn (WeaponBehavior's WPNSneakReady_SM), and in
	// every other locomotion, "moveStart" sets off, and "moveStartAnimated" is nobody's: both go, the animated one first,
	// and the graph in use takes its own. A moving graph is told again with "moveStart" alone: "moveStartAnimated" is a
	// wildcard of the sneak's locomotion, which would play its set-off clip again from its walk every RESYNC.
	struct Names
	{
		const char* first = nullptr;
		const char* second = nullptr;  // null: none
	};
	constexpr Names NamesOf(Event a_event, bool a_sneakingHumanoid)
	{
		switch (a_event) {
		case Event::kStart:
			return a_sneakingHumanoid ? Names{ "moveStartAnimated", "moveStart" } : Names{ "moveStart" };
		case Event::kStillMoving:
			return Names{ "moveStart" };
		case Event::kStop:
		default:
			return Names{ "moveStop" };
		}
	}

	struct Step
	{
		bool              moving = false;  // what the graph was told last, and as far as we can tell does
		Clock::time_point nextResync{};    // when it is told again
		const char*       resent = nullptr;  // a resend the graph took (it was in the other state), for the log
		bool              restarted = false;  // a_restart's set-off was sent (whatever the graph answered)
		bool              restartTaken = false;  // ... and the graph took it (for the log: it does not change what is held)
		// The set-off check (SET_OFF_CHECK): until when a refused set-off is tested with a stop on every frame, kept for the
		// next step's a_setOffCheck; none while the puppet moves, or stands with its owner's copy at or below START. One that
		// has run out stays (in the past), so a graph that keeps refusing gets one check per set-off, then the RESYNC alone.
		Clock::time_point setOffCheck{};
		bool              setOffFound = false;  // the check's stop was taken: the graph had set off on the start it refused (the log)
	};

	// Whether a moving puppet is told to set off again this frame (Drive's a_restart): a sneaking humanoid whose weapon
	// has just reached its holster. Holstered mid sneak-walk, its graph goes from the weapon-drawn sneak
	// (WeaponBehavior's WPNSneakReady_SM) to the weapon-away one (MTBehavior's MTSneakIdleLocomotion_SM) and lands in its
	// sneak IDLE, which refuses the resync's "moveStart" (NamesOf): with nothing else telling it, the friend's stand-in
	// slid along crouched until they stopped. A refusal can't tell "already walking" from "held in the sneak idle", so the
	// holster ending is the sign. a_wasSheathed is the weapon's last frame (true when not known: no restart).
	constexpr bool RestartAfterHolster(bool a_sneakingHumanoid, bool a_moving, float a_speed, bool a_wasSheathed, bool a_sheathed)
	{
		return a_sneakingHumanoid && a_moving && a_speed > START && !a_wasSheathed && a_sheathed;
	}

	// One frame: a_moving and a_nextResync as the last step left them, a_speed the owner's copy's speed.
	// a_notify(Event) sends the event and says whether the graph took it. a_restart (RestartAfterHolster): a moving
	// graph is sent a start (kStart: sneaking, "moveStartAnimated" too) rather than waiting on the resync, and is held to
	// be moving whatever it answers; a graph that was in fact still walking replays its set-off clip once.
	// a_setOffCheck: the last step's setOffCheck (a caller that keeps none gets the RESYNC alone).
	template <class Notify>
	Step Drive(bool a_moving, Clock::time_point a_nextResync, float a_speed, Clock::time_point a_now, Notify&& a_notify, bool a_restart = false,
		Clock::time_point a_setOffCheck = {})
	{
		Step       step{ a_moving, a_nextResync };
		const bool due = a_now >= a_nextResync;
		bool       resync = false;
		if (a_moving && a_restart && a_speed >= STOP) {
			step.restartTaken = a_notify(Event::kStart);
			step.restarted = true;
			resync = true;
		} else if (!a_moving && a_speed > START) {
			step.moving = a_notify(Event::kStart);
			// A graph that walks already refuses the start too (a stand-in back in its walk, a mirror its own AI
			// had walking when mirroring began), and it went on walking at a walk's pace (Speed 0) while its
			// owner's copy ran: a stop it takes shows that, and it starts again. A graph held by an idle (a dog
			// sitting) refuses the stop as well, only a locomotion state takes it, and is left to IdleRelease.
			// A set-off refused and then acted on (SET_OFF_CHECK) is tested on every frame of the check, from the frame
			// after the refusal: a stop sent with the refused start would reach the graph before it set off.
			const bool none = a_setOffCheck == Clock::time_point{};
			const bool checking = !none && a_now < a_setOffCheck;
			if (!step.moving && (due || checking)) {
				resync = due;
				if (a_notify(Event::kStop)) {
					step.moving = a_notify(Event::kStart);
					step.resent = "moveStop and moveStart";
					step.setOffFound = checking;
				}
			}
			if (!step.moving) {
				step.setOffCheck = none ? a_now + SET_OFF_CHECK : a_setOffCheck;
			}
		} else if (a_moving && a_speed < STOP) {
			// Taken for done even if refused (mid-jump): the resync below sends it again.
			a_notify(Event::kStop);
			step.moving = false;
		} else if (due) {
			resync = true;
			if (a_notify(a_moving ? Event::kStillMoving : Event::kStop)) {
				step.resent = a_moving ? "moveStart" : "moveStop";
			}
		}
		if (resync || step.moving != a_moving) {
			step.nextResync = a_now + RESYNC;
		}
		return step;
	}

	// Whether the a_count-th time something keeps happening is worth a log line: the first few, then every
	// 50th (one that keeps coming back means something else drives the graph).
	constexpr bool Loggable(std::uint32_t a_count)
	{
		return a_count <= 5 || a_count % 50 == 0;
	}
}
