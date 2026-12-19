#pragma once

#include "game/MotionPath.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>

// How a puppet is moved from one engine frame to the next (glide). Placed on its path (MotionPath.h) every frame, a friend's
// stand-in jumped through space: the path joins states 30 times a second with straight lines, each state's stamp a few ms
// off the moment the sender's game really had the player there, so every 33 ms stretch of it has a speed of its own, and
// the body was put on it at whatever moment its update ran. The rig measured it 19.5% off its pace frame to frame on a LAN.
//
// Driven instead, it is moved by a velocity on the time its update runs (Puppets::GlideClock: the engine frame timer's time,
// the other choice, gives each frame the length of the one before it, a stall and a leap on frames of uneven length), and
// what it is off its path is blended out gently:
//   - the velocity is the path's own, averaged over the next LOOK_AHEAD (the stand-in is drawn in the past, so the points
//     ahead are real states: the average sees a stop or a turn coming and adds no lag) and eased with half that as its time
//     constant (the ease's lag is the half window's lead), so a stamp's noise moves it by a few percent, smoothly;
//   - the step is that velocity times the frame's time, plus a part of how far the body would then be from the path:
//     (1 - e^(-dt/blend)) of it, no more than CORRECT_MAX units a second (HURRY_MAX further off than CATCH_UP_FROM);
//   - running, it never steps back against its velocity: it slows instead;
//   - placed on the path only on its first frame, after a stall (no frame for MAX_FRAME), or when further off than SNAP.
//   - its height taken from its path at the frame's time instead (Tuning::heightFromPath, what stand-ins do): a jump's
//     arc and its landing are the friend's, not rounded by the average.
// Kept free of the game so it can be tested.
namespace MotionDrive
{
	using Clock = MotionPath::Clock;

	struct Vec
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;

		constexpr Vec operator+(const Vec& a_o) const { return { x + a_o.x, y + a_o.y, z + a_o.z }; }
		constexpr Vec operator-(const Vec& a_o) const { return { x - a_o.x, y - a_o.y, z - a_o.z }; }
		constexpr Vec operator*(float a_k) const { return { x * a_k, y * a_k, z * a_k }; }
		constexpr float Dot(const Vec& a_o) const { return x * a_o.x + y * a_o.y + z * a_o.z; }
		[[nodiscard]] float Length() const { return std::sqrt(Dot(*this)); }
		[[nodiscard]] float LengthXY() const { return std::sqrt(x * x + y * y); }
	};

	inline Vec Of(const MotionPath::Point& a_point) { return { a_point.x, a_point.y, a_point.z }; }

	struct Tuning  // starting values; the rig tunes them
	{
		float lookAhead = 0.1f;      // s: the window ahead the velocity is the path's average over (three states of a friend's)
		float blend = 0.25f;         // s: the time constant what it is off its path is blended out with
		float correctMax = 160.0f;   // u/s: the most that adds to its speed (about a walk)
		float catchUpFrom = 96.0f;   // u: further off than this it hurries ...
		float hurryBlend = 0.12f;    // s: ... blended out this fast
		float hurryMax = 400.0f;     // u/s: ... and adding up to this
		float snap = 256.0f;         // u: further off than this it is put there (StateBuffer::SNAP_DISTANCE)
		float maxFrame = 0.25f;      // s: a longer frame is a stall: put there (EngineClock::MAX_FRAME)
		float moving = 50.0f;        // u/s: faster than this a step never goes back against the velocity
		// Its height from its path at the frame's time, not glided: only the way across the ground is driven by the eased
		// velocity. Glided, a jump's arc is rounded by the average (the rig, 2026-11-29: 9 u under the friend's peak, a landing
		// eased over 200 ms); its height has no stamp noise worth smoothing (a body on the ground goes up or down as the ground
		// does), and taken from the path it is the friend's, drawn with the rest of the path's time.
		bool heightFromPath = false;
	};

	inline constexpr Tuning DEFAULT{};

	// A mirrored NPC's states come 50 to 100 ms apart: its window is two of their gaps, within these.
	inline constexpr float MIN_LOOK_AHEAD = 0.05f;
	inline constexpr float MAX_LOOK_AHEAD = 0.2f;

	struct State  // per puppet
	{
		bool              started = false;  // false: its next step starts from where it is found (or is put on its path)
		Vec               position{};       // where it is drawn
		Vec               velocity{};       // the eased path velocity (what it is driven by)
		Clock::time_point at{};             // the frame time of its last step
	};

	struct Step
	{
		Vec   position;          // where to put it
		Vec   displacement;      // how far that is from where it was
		Vec   velocity;          // displacement over the frame's time: what the body is really drawn doing
		float heading = 0.0f;    // its path's heading at the frame's time (radians)
		float error = 0.0f;      // how far it was from its path before the step
		bool  placed = false;    // put on its path (first frame, a stall, far off): no blend
		bool  stepped = false;   // it moved this frame (false: the frame's second update, or it started from where it was)
	};

	// How an update moved a puppet (the dev probe's mode column): put on its path by placing (the place drive, or a stand-in
	// switching frames), glided, put on its path while gliding (its first frame, a stall, far off, a new space), or moved by
	// the engine with our step (puppetdrive move on).
	enum class Moved : std::uint8_t
	{
		kPlaced = 0,
		kGlided = 1,
		kGlidePlaced = 2,
		kEngine = 3,  // moved by the engine's own movement step with our step (EngineDrive.h, puppetdrive move on)
	};

	inline Moved MovedBy(bool a_glide, const Step& a_step)
	{
		return !a_glide ? Moved::kPlaced : a_step.placed ? Moved::kGlidePlaced : Moved::kGlided;
	}

	// The path's average velocity over [a_at, a_at + a_window]. Past the path's end it stands at its last point, so the
	// average comes down to nothing as the path runs out: it eases to a stand where the path ends.
	inline Vec PathVelocity(const MotionPath::Path& a_path, Clock::time_point a_at, float a_window)
	{
		const auto from = a_path.At(a_at);
		const auto to = a_path.At(a_at + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(a_window)));
		if (!from || !to || !(a_window > 0.0f)) {
			return {};
		}
		return (Of(*to) - Of(*from)) * (1.0f / a_window);
	}

	// How fast its path goes up (below 0 down) around a_at, units a second: over a_window centred on it, so at a jump's top or
	// a landing it says the way the friend is going then, not the way they will be (PathVelocity looks ahead). 0 for an empty
	// path or no window.
	inline float VerticalSpeed(const MotionPath::Path& a_path, Clock::time_point a_at, float a_window)
	{
		const auto half = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(a_window * 0.5f));
		const auto from = a_path.At(a_at - half);
		const auto to = a_path.At(a_at + half);
		if (!from || !to || !(a_window > 0.0f)) {
			return 0.0f;
		}
		return (to->z - from->z) / a_window;
	}

	// One engine frame of a puppet: a_frameAt is the time of the update (Puppets::GlideClock), a_path its target's path (at least one
	// point), a_found where the actor is now. A drive not started (a first frame, after a hold, the AI's own update, a
	// placement of the caller's) starts from where it is found when that is within SNAP of its path, else is placed.
	inline Step Advance(State& a_state, const MotionPath::Path& a_path, Clock::time_point a_frameAt, const Tuning& a_tuning = DEFAULT, std::optional<Vec> a_found = std::nullopt)
	{
		Step       out;
		const auto here = a_path.At(a_frameAt);
		if (!here) {
			a_state.started = false;
			out.position = a_found.value_or(a_state.position);
			out.placed = true;
			return out;
		}
		const Vec target = Of(*here);
		out.heading = here->heading;
		const float window = (std::max)(a_tuning.lookAhead, 0.001f);
		const Vec   path = PathVelocity(a_path, a_frameAt, window);
		const auto  place = [&] {
			a_state = { true, target, path, a_frameAt };
			out.position = target;
			out.velocity = path;
			out.placed = true;
			return out;
		};

		if (!a_state.started) {
			if (!a_found) {
				return place();
			}
			out.error = (target - *a_found).Length();
			if (out.error > a_tuning.snap) {
				return place();
			}
			a_state = { true, *a_found, path, a_frameAt };
			out.position = *a_found;
			out.velocity = {};
			return out;
		}
		const float dt = std::chrono::duration<float>(a_frameAt - a_state.at).count();
		if (dt <= 0.0f) {  // a second update in one engine frame
			out.position = a_state.position;
			out.error = (target - a_state.position).Length();
			return out;
		}
		out.error = (target - a_state.position).Length();
		if (dt > a_tuning.maxFrame || out.error > a_tuning.snap) {
			return place();
		}

		// Its height from its path (Tuning::heightFromPath): what follows is driven across the ground alone.
		const bool flat = a_tuning.heightFromPath;
		Vec        pathVelocity = path;
		Vec        eased = a_state.velocity;
		Vec        aim = target;
		if (flat) {
			pathVelocity.z = 0.0f;
			eased.z = 0.0f;
			aim.z = a_state.position.z;
		}
		// The path's velocity eased with half the window as its time constant: its lag is the window's lead.
		const Vec velocity = eased + (pathVelocity - eased) * (1.0f - std::exp(-dt / (window * 0.5f)));
		// What the body would be off its path after the velocity's step, partly blended out.
		const Vec   off = aim - (a_state.position + velocity * dt);
		const float offBy = off.Length();
		const bool  hurry = offBy > a_tuning.catchUpFrom;
		Vec         correction = off * (1.0f - std::exp(-dt / (hurry ? a_tuning.hurryBlend : a_tuning.blend)));
		const float cap = (hurry ? a_tuning.hurryMax : a_tuning.correctMax) * dt;
		if (const float length = correction.Length(); length > cap) {
			correction = correction * (cap / length);
		}
		Vec displacement = velocity * dt + correction;
		// Running, it slows rather than stepping back.
		if (const float speed = velocity.Length(); speed > a_tuning.moving) {
			const float along = displacement.Dot(velocity) / speed;
			if (along < 0.0f) {
				displacement = displacement - velocity * (along / speed);
			}
		}
		if (flat) {
			displacement.z = target.z - a_state.position.z;
		}
		a_state.position = a_state.position + displacement;
		a_state.velocity = velocity;
		a_state.at = a_frameAt;
		out.position = a_state.position;
		out.displacement = displacement;
		out.velocity = displacement * (1.0f / dt);
		out.stepped = true;
		return out;
	}

	// A fraction of a turn in [0, 1).
	inline float WrapTurn(float a_turn)
	{
		a_turn -= std::floor(a_turn);
		return a_turn >= 1.0f ? 0.0f : a_turn;
	}

	// The way a_velocity goes against a_heading (radians, 0 along +y, a quarter turn along +x), as the graph's Direction
	// takes it: a fraction of a turn, 0 ahead, 0.25 to the right, 0.5 back, 0.75 to the left.
	inline float DirectionOf(const Vec& a_velocity, float a_heading)
	{
		return WrapTurn((std::atan2(a_velocity.x, a_velocity.y) - a_heading) / (2.0f * std::numbers::pi_v<float>));
	}

	// The legs' Direction from the way the body is drawn going, so they can only show that way: from its velocity while it
	// goes at least FROM_SPEED (slower, a step's direction is noise, and the sender's a_sent is played), moved toward it the
	// short way round at no more than SLEW turns a second, so a vertex of the path never flips the blend for a frame.
	struct Legs
	{
		static constexpr float FROM_SPEED = 60.0f;  // u/s
		static constexpr float SLEW = 3.0f;         // turns a second

		std::optional<float> direction;  // what was played last (none: nothing yet, or since a restart)

		float Next(const Vec& a_velocity, float a_heading, float a_sent, float a_dt)
		{
			const float want = a_velocity.LengthXY() >= FROM_SPEED ? DirectionOf(a_velocity, a_heading) : WrapTurn(a_sent);
			if (!direction || !(a_dt > 0.0f)) {
				direction = direction.value_or(want);
				return *direction;
			}
			float turn = WrapTurn(want - *direction + 0.5f) - 0.5f;  // the short way round, in [-0.5, 0.5)
			const float most = SLEW * a_dt;
			turn = std::clamp(turn, -most, most);
			direction = WrapTurn(*direction + turn);
			return *direction;
		}
	};

	// The window for a mirrored NPC whose states come a_gap seconds apart: two gaps.
	inline float LookAheadFor(float a_gap)
	{
		return std::clamp(2.0f * a_gap, MIN_LOOK_AHEAD, MAX_LOOK_AHEAD);
	}
}
