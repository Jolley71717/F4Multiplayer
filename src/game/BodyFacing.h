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
//   - weapon out (aiming, or ready): the body faces the aim, turned toward it at no more than AIM_TURN, so a flick is a
//     quick turn rather than a snap; the legs go the way they go against it (a strafe, a backpedal, a diagonal);
//   - weapon away, moving forward or to a side: the body turns toward the way it goes, eased (BODY_EASE) and at no more
//     than BODY_TURN, and runs forward; moving back (more than BACK_IN off the look, until less than BACK_OUT: the gap
//     keeps a stick near the line from turning it round and back), it faces the look and backpedals, so a friend backing
//     away from something is drawn stepping back, never a forward run sliding backwards;
//   - a sprint runs where it goes, weapon out or away;
//   - standing, weapon away, the body keeps its facing while the look wanders, and turns to the look once that is more
//     than STAND_TURN off, until it is within STAND_DONE of it.
// The legs' Direction is always the way the friend goes against the heading sent (from their velocity over the ground,
// smoothed over VELOCITY_TAU, or from their graph's Direction when they go slower than FROM_SPEED), continuous, never
// snapped to a quarter turn. Leaving first person (to third, a dialogue, VATS) the heading turns to our own at no more
// than AIM_TURN instead of jumping there, and then is ours again; entering it, it starts from the heading last sent.
// Sender-side only: the same fields, no protocol change; an older friend's game draws it too. Kept free of the game so it
// can be tested.
namespace BodyFacing
{
	inline constexpr float TURN = 2.0f * std::numbers::pi_v<float>;
	inline constexpr float DEGREES = TURN / 360.0f;

	inline constexpr float AIM_TURN = 720.0f * DEGREES;   // radians a second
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
			float target = *heading;
			float rate = BODY_TURN;
			float ease = BODY_EASE;
			if (moving) {
				turning = false;
				const float off = std::abs(Between(a_in.yaw, travel));
				backward = backward ? off > BACK_OUT : off > BACK_IN;
				if (a_in.sprinting) {
					backward = false;
					target = travel;
				} else if (a_in.weaponDrawn) {
					target = a_in.yaw;
					rate = AIM_TURN;
					ease = 0.0f;
				} else {
					target = backward ? a_in.yaw : travel;
				}
			} else {
				backward = false;
				if (a_in.weaponDrawn) {
					turning = false;
					target = a_in.yaw;
					rate = AIM_TURN;
					ease = 0.0f;
				} else {
					const float off = std::abs(Between(*heading, a_in.yaw));
					turning = turning ? off > STAND_DONE : off > STAND_TURN;
					target = turning ? a_in.yaw : *heading;
				}
			}
			heading = Step(*heading, target, rate, ease, dt);
			out.heading = *heading;
			out.direction = moving ? WrapTurn((travel - *heading) / TURN) : 0.0f;
			out.shaped = true;
			return out;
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
