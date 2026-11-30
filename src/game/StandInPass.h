#pragma once

#include <chrono>
#include <cmath>
#include <optional>

#include "StandInSpace.h"

// Our player walks through a friend's stand-in it is held by, or that is put into its body. Kept free of the game so it
// can be tested.
//
// A stand-in has a body like any actor's, and it is put where its friend stands every frame: it has no AI to step out of
// our way, and no push moves it. Two ways that went wrong (a group of five, 0.26.0):
// - held: friends standing close round a player kept them from moving at all. Walked into dead-centre one stand-in was a
//   pillar (a walk at it dead-centre pressed the two bodies to about 43 units apart and stopped there), a friend in a doorway shut
//   it, and two friends with a gap narrower than a body between them shut it too.
// - pushed: a stand-in put closer to us than two bodies touching (their game saw us a moment late as both moved, they came
//   onto our spot by a door or fast travel and StandInSpace drew them a step away, or a crowd shoved them in their game)
//   pushed our body out of it, sideways and off walls and billboards.
// So our player is let through a stand-in for a while: once we have pushed at it for PASS_AFTER (a body one bumps into
// is a body for a moment), or at once when it is put inside our body (so it never pushes us). Only its body and ours stop
// meeting: it stays drawn where its friend stands, and their game is as it was. It is solid again once we are clear of it.
// Each stand-in is judged alone, so any number of them is the same: none holds us, none pushes us.
namespace StandInPass
{
	using Clock = std::chrono::steady_clock;
	using Point = StandInSpace::Point;

	constexpr float PUSHED = 0.25f;                                  // movement input that counts as pushing (keys give 1; a slow
	                                                                 // walk on the stick, 0.4, was held dead-centre on the rig)
	constexpr float AHEAD = 0.17f;                                   // the cosine between our push and the way to it (80 degrees):
	                                                                 // anything we push against at all, a friend to one side of a gap too
	constexpr auto  PASS_AFTER = std::chrono::milliseconds{ 1500 };  // pushing at it this long: we walk through
	constexpr auto  LAPSE = std::chrono::milliseconds{ 300 };        // a push let go of no longer than this is still one push

	// By the room a body takes on the ground (StandInSpace::CLEAR, or CLEAR_ARMOR in power armor): two bodies standing touch
	// at about 1.4 of it (56 units, as measured), and pushing into one, walking or running, presses them to about 1.08 (43.2
	// to 46 units, on the rig), where a walk dead-centre is held.
	constexpr float Deep(float a_clear) { return a_clear * 1.05f; }   // closer than this, it was put into our body: no push of
	                                                                  // ours gets there (StandInSpace's 40-unit step out from our spot is inside)
	constexpr float Inside(float a_clear) { return a_clear * 1.3f; }  // closer than this and we are not pushing at it: it came into us
	constexpr float Touch(float a_clear) { return a_clear * 1.6f; }   // closer than this, it can be what holds us
	constexpr float Apart(float a_clear) { return a_clear * 1.8f; }   // this far apart, it is solid to us again

	enum class Why
	{
		kNone,
		kPushed,  // we pushed at it for PASS_AFTER
		kInside,  // it was put inside our body
	};

	// Our own player this frame.
	struct Us
	{
		Point at;
		float heading = 0.0f;  // radians, 0 along +y, a quarter turn along +x
		float inputX = 0.0f;   // the movement input the game reads: to our right
		float inputY = 0.0f;   // and ahead
	};

	struct State
	{
		bool                             through = false;  // our player is let through it
		Why                              why = Why::kNone;  // why, while through
		std::optional<Clock::time_point> pushSince;         // when the push at it began
		std::optional<Clock::time_point> pushLast;          // the last frame we pushed at it
		Clock::time_point                since{};           // when we were let through
		bool                             began = false;     // let through this frame (for the log and the count)
		bool                             ended = false;     // solid again this frame
	};

	inline void Reset(State& a_state)
	{
		a_state = {};
	}

	// How long we have pushed at it so far (none: not pushing).
	inline Clock::duration Pushed(const State& a_state, Clock::time_point a_now)
	{
		return a_state.pushSince ? a_now - *a_state.pushSince : Clock::duration::zero();
	}

	// Whether our player is let through this stand-in this frame. a_drawn: where it is drawn, whichever is nearer us of where
	// it stands and where it is being put. a_clear: StandInSpace::CLEAR, or CLEAR_ARMOR when either of us is in power armor.
	inline bool Frame(State& a_state, const Point& a_drawn, const Us& a_us, float a_clear, Clock::time_point a_now)
	{
		a_state.began = false;
		a_state.ended = false;
		const bool numbers = std::isfinite(a_drawn.x) && std::isfinite(a_drawn.y) && std::isfinite(a_drawn.z) && std::isfinite(a_us.at.x) && std::isfinite(a_us.at.y) &&
		                     std::isfinite(a_us.at.z) && std::isfinite(a_us.heading) && std::isfinite(a_us.inputX) && std::isfinite(a_us.inputY) && std::isfinite(a_clear) && a_clear > 0.0f;
		if (!numbers) {
			// Nothing to go by: left as it is (made solid now, it could be inside us and push us out), the push not timed.
			a_state.pushSince.reset();
			a_state.pushLast.reset();
			return a_state.through;
		}

		const bool  sameFloor = std::abs(a_drawn.z - a_us.at.z) < StandInSpace::TALL;
		const float toX = a_drawn.x - a_us.at.x;
		const float toY = a_drawn.y - a_us.at.y;
		const float apart = std::hypot(toX, toY);

		if (a_state.through) {
			// Solid again only once clear of it, or on another floor: never while it could still be in our body.
			if (!sameFloor || apart >= Apart(a_clear)) {
				a_state.through = false;
				a_state.why = Why::kNone;
				a_state.ended = true;
				a_state.pushSince.reset();
				a_state.pushLast.reset();
			}
			return a_state.through;
		}

		// Pushing at it: touching, and our push at all toward it (on our very spot, whichever way we push).
		bool        pressed = false;
		const float push = std::hypot(a_us.inputX, a_us.inputY);
		if (push >= PUSHED && sameFloor && apart < Touch(a_clear)) {
			// Our push on the ground: ahead is (sin, cos) of our heading, our right (cos, -sin).
			const float s = std::sin(a_us.heading);
			const float c = std::cos(a_us.heading);
			const float dirX = (a_us.inputX * c + a_us.inputY * s) / push;
			const float dirY = (-a_us.inputX * s + a_us.inputY * c) / push;
			pressed = apart < StandInSpace::SAME || (toX * dirX + toY * dirY) / apart >= AHEAD;
		}

		// Put inside our body: through at once, before it pushes us. Deeper than any walk of ours takes us, whatever we do;
		// pressed into us while we are not pushing at it, it came to us. Run into, it is a body: the push below times it.
		if (sameFloor && (apart < Deep(a_clear) || (apart < Inside(a_clear) && !pressed))) {
			a_state.through = true;
			a_state.why = Why::kInside;
			a_state.since = a_now;
			a_state.began = true;
			a_state.pushSince.reset();
			a_state.pushLast.reset();
			return true;
		}

		if (pressed) {
			// Whether we move meanwhile does not count: in a crowd we are jostled about while held.
			if (!a_state.pushSince || !a_state.pushLast || a_now - *a_state.pushLast > LAPSE) {
				a_state.pushSince = a_now;
			}
			a_state.pushLast = a_now;
			if (a_now - *a_state.pushSince >= PASS_AFTER) {
				a_state.through = true;
				a_state.why = Why::kPushed;
				a_state.since = a_now;
				a_state.began = true;
				a_state.pushLast.reset();  // pushSince stays, for the log: how long we pushed
			}
		} else if (a_state.pushLast && a_now - *a_state.pushLast > LAPSE) {
			a_state.pushSince.reset();
			a_state.pushLast.reset();
		}
		return a_state.through;
	}

	// The engine's side, kept free of it: whether the stand-in's character controller is to have the flag that lets
	// characters through it set or taken off this frame. a_through: StandInPass::Frame's answer; a_has: the flag is on it
	// now; a_ours: we set it on this controller (and it is still the one we set it on); a_down: the stand-in is down (the
	// engine's own essential-down start sets the flag, and its end takes it off: never ours to take off then).
	enum class Flag
	{
		kLeave,
		kSet,
		kClear,
	};

	inline Flag FlagDo(bool a_through, bool a_has, bool a_ours, bool a_down)
	{
		if (a_through) {
			return a_has ? Flag::kLeave : Flag::kSet;
		}
		return a_has && a_ours && !a_down ? Flag::kClear : Flag::kLeave;
	}
}
