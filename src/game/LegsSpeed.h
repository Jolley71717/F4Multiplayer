#pragma once

#include "game/MoveSync.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>

// The locomotion of a puppet the engine's movement step drives (puppetdrive move on, EngineDrive.h), and a watch for its legs
// standing still while it moves (dev: the rig's log).
//
// Two things start and stop a graph's locomotion. Our MoveSync (MoveSync.h) sends moveStart and moveStop across 25 and 10 u/s
// and every 500 ms tells the graph again. The engine's own graph Speed channel poll (+DF3710, ID 2235182) reads the process's
// desired speed (MiddleHighProcessData+0x428) on every animation update and queues the engine's move start or move stop
// action (default objects 0x5E and 0x5F, through +CFE9D0) as it crosses 5 u/s. ActionMoveStart and ActionMoveStop, as the
// graph completes them, set iSyncIdleLocomotion 1 and 0 (+CEC720, ID 2231477). With the mode on, the desired speed a
// moving puppet was fed was the speed its body was drawn going this frame, which drops near 0 on a frame the body is
// ahead of its path (it slows rather than steps back), is put on it, or its step is skipped. The channel then queued a
// stop while ours said moving, and the legs stood still under a moving body until our next retell, up to 500 ms later
// (the log's "graph was out of step ... (moving=true); sent moveStart again"). And MoveSync decided by its friend's
// reported speed while the body caught up with its path at up to 240 u/s on its own.
//
// So with the mode on both decide by one speed: MoveSync by the body's drawn speed, smoothed (Smooth), and the speed fed to
// the process (Fed) is 0 while it stands and at least MoveSync::STOP while it moves, so the channel's 5 u/s crossing comes
// only with ours. Kept free of the game so it can be tested.
namespace LegsSpeed
{
	using Clock = std::chrono::steady_clock;

	// The drawn speed's time constant: a frame's jitter is smoothed out, a stop is followed within about a quarter second.
	inline constexpr float SMOOTH = 0.08f;  // s

	struct State
	{
		float speed = 0.0f;
		bool  started = false;
	};

	// a_drawn, the speed the body is drawn going this frame, smoothed over a_dt seconds. Not finite: kept as it was.
	[[nodiscard]] inline float Smooth(State& a_state, float a_drawn, float a_dt)
	{
		if (!std::isfinite(a_drawn)) {
			return a_state.speed;
		}
		a_drawn = (std::max)(a_drawn, 0.0f);
		if (!a_state.started || !(a_dt >= 0.0f) || !std::isfinite(a_dt)) {
			a_state = { a_drawn, true };
			return a_state.speed;
		}
		a_state.speed += (a_drawn - a_state.speed) * (1.0f - std::exp(-a_dt / SMOOTH));
		return a_state.speed;
	}

	// The desired speed given to a puppet's process: 0 while its locomotion stands (as with the mode off), and while it moves
	// the speed it is drawn going, at least MoveSync::STOP: above the 5 u/s the engine's Speed channel stops it at.
	[[nodiscard]] inline float Fed(bool a_moving, float a_drawn)
	{
		if (!a_moving) {
			return 0.0f;
		}
		return std::isfinite(a_drawn) ? (std::max)(a_drawn, MoveSync::STOP) : MoveSync::STOP;
	}

	// The watch for legs still under a moving body: a person's copy (a stand-in or a mirrored NPC) going faster than FAST
	// (the speed the engine itself counts as moving: its Speed channel's move start and stop, +DF3710, so a sneak walk too) for
	// longer than FOR with no footstep (its graph's FootLeft or FootRight event, sent only by a locomotion clip as it plays:
	// the engine's own word that its legs move, not what we sent) for FOR. A warning each episode, at most one per WARN_GAP
	// for one actor, all counted.
	inline constexpr float FAST = 5.0f;             // u/s
	inline constexpr float FOR = 1.0f;              // s
	inline constexpr float WARN_GAP = 10.0f;        // s

	struct Watch
	{
		float         fastFor = 0.0f;  // s it has gone faster than FAST
		std::uint32_t feet = 0;        // the footsteps seen at the last look
		Clock::time_point lastFoot{};  // when the count last went up (or the watch started)
		Clock::time_point lastWarn{};
		bool          warnedThisTime = false;  // this episode has been counted
		bool          started = false;
	};

	enum class Seen : std::uint8_t
	{
		kNone,
		kGlide,         // an episode: count it
		kGlideLogged,   // ... and log it (not within WARN_GAP of the last line)
	};

	// One look: a_speed the body's speed (u/s) over the a_dt seconds since the last, a_feet the footsteps counted so far.
	[[nodiscard]] inline Seen Look(Watch& a_watch, float a_speed, float a_dt, std::uint32_t a_feet, Clock::time_point a_now)
	{
		if (!a_watch.started) {
			a_watch = {};
			a_watch.started = true;
			a_watch.feet = a_feet;
			a_watch.lastFoot = a_now;
			return Seen::kNone;
		}
		if (a_feet != a_watch.feet) {
			a_watch.feet = a_feet;
			a_watch.lastFoot = a_now;
		}
		if (std::isfinite(a_speed) && a_speed > FAST && std::isfinite(a_dt) && a_dt > 0.0f) {
			a_watch.fastFor += (std::min)(a_dt, FOR);
		} else {
			a_watch.fastFor = 0.0f;
			a_watch.warnedThisTime = false;
			return Seen::kNone;
		}
		const float sinceFoot = std::chrono::duration<float>(a_now - a_watch.lastFoot).count();
		if (a_watch.fastFor <= FOR || sinceFoot <= FOR) {
			a_watch.warnedThisTime = false;  // its legs moved: a later stall is another episode
			return Seen::kNone;
		}
		if (a_watch.warnedThisTime) {
			return Seen::kNone;
		}
		a_watch.warnedThisTime = true;
		const bool log = a_watch.lastWarn == Clock::time_point{} || std::chrono::duration<float>(a_now - a_watch.lastWarn).count() >= WARN_GAP;
		if (log) {
			a_watch.lastWarn = a_now;
		}
		return log ? Seen::kGlideLogged : Seen::kGlide;
	}
}
