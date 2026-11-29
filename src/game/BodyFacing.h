#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

// The facing and the legs' Direction a player's state carries (public issue #704: a friend playing in first person looked
// worse on the other screen). Our state sends our heading (data.angle.z) and our graph's Direction. In third person that
// is the body the engine shows: weapon away it turns the body to run where it goes, weapon out it faces the aim, and the
// graph's Direction is the way the legs go against it. In first person the heading is the camera's yaw, turned at once by
// every flick and nudge of the mouse or the right stick, so a friend's stand-in spun on the spot without a step, and ran
// sideways or backwards wherever the look was not the way (run 2 on the rig, first person on the keyboard throughout: its
// heading never turned and its graph's Direction read only 0, 0.25, 0.5 and 0.75, as the keys go; whether a stick's
// diagonals read as quarter turns in first person is not known, so the Direction sent no longer comes from the graph
// there). In first person the state now carries what a third-person body would do:
//   - weapon out (aiming, or ready), or an object held (the grab key: a carried box, a dragged body): the body faces the
//     look exactly, as a third-person body does with its weapon out, and the legs go the way they go against it (a strafe,
//     a backpedal, a diagonal). Exactly, not turned toward it: see "a frame" below;
//   - weapon away, moving forward or to a side: the body turns toward the way it goes, eased (BODY_EASE) and at no more
//     than BODY_TURN, and runs forward; moving back (more than BACK_IN off the look, until less than BACK_OUT: the gap
//     keeps a stick near the line from turning it round and back), it faces the look and backpedals, so a friend backing
//     away from something is drawn stepping back, never a forward run sliding backwards;
//   - a sprint runs where it goes, weapon out or away (an object held, it faces the look);
//   - standing, weapon away, the body keeps its facing while the look wanders, and turns to the look once that is more
//     than STAND_TURN off, until it is within STAND_DONE of it.
// The legs' Direction is always the way the friend goes against the heading sent (from their velocity over the ground,
// smoothed over VELOCITY_TAU, or from their graph's Direction when they go slower than FROM_SPEED), continuous, never
// snapped to a quarter turn. Leaving first person (to third, a dialogue, VATS) with the weapon away and empty hands, the
// heading turns to our own at no more than AIM_TURN instead of jumping there, and then is ours again; entering it, it
// starts from the heading last sent.
//
// A frame: the friend's game puts things relative to the heading sent. An object we carry (our MovedObjects sends its pose
// in our yaw's frame, theirs draws it in the stand-in's: ObjectShare::HolderFrame), the stand-in's aim point and arms
// (Puppets::Aim: the heading with the pitch), and a shot or launch whose own aim did not come with it (InertShots, by
// Puppets::AimOf). So while any of those is in play (weapon out, or an object held: FacesLook) the heading sent is our yaw
// itself, one frame at both ends. Turned toward the aim instead (at 720 degrees a second, as this first had it), or facing
// the way it runs with an object held, a carried box was drawn up to 75 u off where the friend held it, and the arms and
// such shots trailed every flick. With the weapon away and empty hands nothing is put relative to it but the stand-in's
// look-at point at rest, which then goes with the body: the yaw itself is not sent, so where a friend looks past their
// body (45 degrees at most standing) is not shown.
// Sender-side only: the same fields, no protocol change; an older friend's game draws it too. Kept free of the game so it
// can be tested.
namespace BodyFacing
{
	inline constexpr float TURN = 2.0f * std::numbers::pi_v<float>;
	inline constexpr float DEGREES = TURN / 360.0f;

	inline constexpr float AIM_TURN = 720.0f * DEGREES;   // radians a second: leaving first person, turned to our own heading
	inline constexpr float BODY_TURN = 450.0f * DEGREES;  // radians a second: a third-person body turns round in 0.4 s
	inline constexpr float BODY_EASE = 0.08f;             // seconds: the last of a turn eases in
	inline constexpr float BACK_IN = 120.0f * DEGREES;
	inline constexpr float BACK_OUT = 100.0f * DEGREES;
	inline constexpr float STAND_TURN = 45.0f * DEGREES;
	inline constexpr float STAND_DONE = 5.0f * DEGREES;
	inline constexpr float SETTLED = 2.0f * DEGREES;  // leaving first person: ours again within this
	inline constexpr float MOVING = 25.0f;              // u/s: MoveSync::START
	inline constexpr float FROM_SPEED = 60.0f;          // u/s: MotionDrive::Legs::FROM_SPEED
	inline constexpr float VELOCITY_TAU = 0.1f;         // seconds
	inline constexpr float JUMPED = 2000.0f;            // u/s: faster between two states is a load or a move, not a way

	// a_to less a_from, the short way round, in [-pi, pi).
	inline float Between(float a_from, float a_to)
	{
		float d = std::fmod(a_to - a_from + TURN * 0.5f, TURN);
		if (d < 0.0f) {
			d += TURN;
		}
		return d - TURN * 0.5f;
	}

	// A fraction of a turn in [0, 1) (the graph's Direction).
	inline float WrapTurn(float a_turn)
	{
		a_turn -= std::floor(a_turn);
		return a_turn >= 1.0f ? 0.0f : a_turn;
	}

	// The way a_vx, a_vy goes (radians, 0 along +y, a quarter turn along +x: the engine's heading).
	inline float Yaw(float a_vx, float a_vy)
	{
		return std::atan2(a_vx, a_vy);
	}

	struct Input
	{
		float yaw = 0.0f;              // our heading (data.angle.z): in first person the camera's
		float graphDirection = -1.0f;  // our graph's Direction, [0, 1); below 0 none
		float vx = 0.0f;               // our velocity over the ground since the last state, u/s
		float vy = 0.0f;
		float speed = 0.0f;  // what our legs play (Gait::Reported)
		bool  firstPerson = false;
		bool  weaponDrawn = false;
		bool  holding = false;  // an object held with the grab key (a box, a body): carried along the look
		bool  sprinting = false;
		float seconds = 0.0f;  // since the last state
	};

	struct Output
	{
		float heading = 0.0f;    // radians
		float direction = 0.0f;  // [0, 1)
		bool  shaped = false;    // not our own heading and Direction as they were
	};

	struct Body
	{
		std::optional<float> heading;  // the heading last sent
		float                vx = 0.0f, vy = 0.0f;  // our velocity, smoothed
		bool                 backward = false;      // moving back, facing the look (weapon away)
		bool                 turning = false;       // standing, turning to the look (weapon away)
		bool                 settling = false;      // out of first person, turning to our own heading

		Output Next(const Input& a_in)
		{
			if (!std::isfinite(a_in.yaw)) {
				return { .heading = a_in.yaw };  // the state is not sent (PlayerState::IsFinite), and nothing here is kept
			}
			const bool  finite = std::isfinite(a_in.vx) && std::isfinite(a_in.vy) && std::isfinite(a_in.seconds);
			const float dt = finite ? std::clamp(a_in.seconds, 0.0f, 0.25f) : 0.0f;
			const float keep = dt > 0.0f ? std::exp(-dt / VELOCITY_TAU) : 1.0f;
			vx = vx * keep + (finite ? a_in.vx : 0.0f) * (1.0f - keep);
			vy = vy * keep + (finite ? a_in.vy : 0.0f) * (1.0f - keep);
			const bool  moving = a_in.speed > MOVING;
			const bool  fromVelocity = moving && std::sqrt(vx * vx + vy * vy) >= FROM_SPEED;
			const float graph = a_in.graphDirection >= 0.0f ? a_in.graphDirection : 0.0f;
			// The way we go, as a heading: over the ground, or by our graph against our own heading.
			const float travel = fromVelocity ? Yaw(vx, vy) : a_in.yaw + graph * TURN;

			Output out;
			if (!a_in.firstPerson) {
				backward = turning = false;
				if (a_in.weaponDrawn || a_in.holding) {
					settling = false;  // our heading is the frame: taken at once (FacesLook)
				}
				if (!heading || !settling) {
					settling = false;
					heading = a_in.yaw;
					out.heading = a_in.yaw;
					out.direction = a_in.graphDirection >= 0.0f ? WrapTurn(a_in.graphDirection) : 0.0f;
					return out;
				}
				heading = Step(*heading, a_in.yaw, AIM_TURN, 0.0f, dt);
				settling = std::abs(Between(*heading, a_in.yaw)) > SETTLED;
				if (!settling) {
					heading = a_in.yaw;
				}
				out.heading = *heading;
				out.direction = WrapTurn((travel - *heading) / TURN);
				out.shaped = settling;
				return out;
			}

			settling = true;  // leaving first person, turn to our own heading
			if (!heading) {
				heading = a_in.yaw;
			}
			if (moving) {
				const float off = std::abs(Between(a_in.yaw, travel));
				backward = backward ? off > BACK_OUT : off > BACK_IN;
			} else {
				backward = false;
			}
			if (FacesLook(a_in, moving)) {
				turning = false;
				heading = a_in.yaw;
				out.heading = a_in.yaw;
				out.direction = moving ? WrapTurn((travel - a_in.yaw) / TURN) : 0.0f;
				out.shaped = true;
				return out;
			}
			float target = *heading;
			if (moving) {
				turning = false;
				if (a_in.sprinting) {
					backward = false;
					target = travel;
				} else {
					target = backward ? a_in.yaw : travel;
				}
			} else {
				const float off = std::abs(Between(*heading, a_in.yaw));
				turning = turning ? off > STAND_DONE : off > STAND_TURN;
				target = turning ? a_in.yaw : *heading;
			}
			heading = Step(*heading, target, BODY_TURN, BODY_EASE, dt);
			out.heading = *heading;
			out.direction = moving ? WrapTurn((travel - *heading) / TURN) : 0.0f;
			out.shaped = true;
			return out;
		}

		// Whether, in first person, the heading sent is our yaw exactly: something the friend's game puts relative to the
		// heading is in play. An object held (sent in our yaw's frame, MovedObjects), or the weapon out (the stand-in's arms
		// aim along the heading, and a shot whose own aim was not sent flies along it), but for a sprint, which lowers it.
		static bool FacesLook(const Input& a_in, bool a_moving)
		{
			return a_in.holding || (a_in.weaponDrawn && !(a_moving && a_in.sprinting));
		}

		// a_from turned toward a_to the short way: eased over a_ease seconds (0: none), and no more than a_rate a second.
		static float Step(float a_from, float a_to, float a_rate, float a_ease, float a_dt)
		{
			const float d = Between(a_from, a_to);
			float       step = a_ease > 0.0f ? d * (1.0f - std::exp(-a_dt / a_ease)) : d;
			const float most = a_rate * a_dt;
			step = std::clamp(step, -most, most);
			float h = a_from + step;
			h = std::fmod(h, TURN);
			return h < 0.0f ? h + TURN : h;
		}
	};
}
