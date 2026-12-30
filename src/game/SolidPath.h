#pragma once

#include <algorithm>
#include <array>
#include <cmath>

// The path a test model is moved along (SolidTest): there and back on a line, or round a circle. Free of the game, so it is
// tested. Headings are the engine's (radians, clockwise from +Y).
namespace SolidPath
{
	inline constexpr float UNITS_PER_METRE = 69.99125f;
	inline constexpr float UNITS_PER_KMH = UNITS_PER_METRE * 1000.0f / 3600.0f;  // units a second
	inline constexpr float ACCELERATION = 350.0f;                                // units a second, each second: 5 m/s2, a brisk car
	inline constexpr float REST = 3.0f;                                          // seconds it stands at each end of the line

	enum class Kind
	{
		kParked,
		kLine,    // length units ahead, a rest, back in reverse, a rest, and again
		kCircle,  // to the right, round a circle of that radius
	};

	struct Drive
	{
		Kind  kind = Kind::kParked;
		float speed = 0.0f;   // units a second
		float length = 0.0f;  // the line's length, or the circle's radius
		float rise = 0.0f;    // how much higher the line's far end is
	};

	struct Pose
	{
		std::array<float, 3> position{};
		float                heading = 0.0f;
	};

	// How far it is after a_seconds from a standing start, speeding up to a_speed.
	[[nodiscard]] inline float Gone(float a_speed, float a_seconds)
	{
		const float gather = a_speed / ACCELERATION;
		return a_seconds <= gather ? 0.5f * ACCELERATION * a_seconds * a_seconds : 0.5f * a_speed * gather + a_speed * (a_seconds - gather);
	}

	// One way along a line, from standing to standing: how long it takes, the top speed it reaches, and where it is meanwhile.
	struct Way
	{
		float length;
		float top;
		float seconds;

		Way(float a_length, float a_speed) :
			length(a_length), top((std::min)(a_speed, std::sqrt(ACCELERATION * a_length))), seconds(a_length / top + top / ACCELERATION)
		{}

		[[nodiscard]] float At(float a_seconds) const
		{
			const float at = std::clamp(a_seconds, 0.0f, seconds);
			return at <= seconds * 0.5f ? Gone(top, at) : length - Gone(top, seconds - at);
		}
	};

	[[nodiscard]] inline bool Valid(const Drive& a_drive)
	{
		return a_drive.kind == Kind::kParked ||
		       (std::isfinite(a_drive.speed) && std::isfinite(a_drive.length) && std::isfinite(a_drive.rise) && a_drive.speed > 0.0f && a_drive.length > 0.0f);
	}

	// Where it is a_seconds after it set off from a_start.
	[[nodiscard]] inline Pose At(const Pose& a_start, const Drive& a_drive, float a_seconds)
	{
		if (a_drive.kind == Kind::kParked || !Valid(a_drive) || !(a_seconds > 0.0f)) {
			return a_start;
		}
		Pose        out = a_start;
		const float s = std::sin(a_start.heading);
		const float c = std::cos(a_start.heading);
		if (a_drive.kind == Kind::kLine) {
			const Way   way{ a_drive.length, a_drive.speed };
			const float leg = way.seconds + REST;
			const float t = std::fmod(a_seconds, 2.0f * leg);
			const float along = t < leg ? way.At(t) : a_drive.length - way.At(t - leg);
			out.position[0] += s * along;
			out.position[1] += c * along;
			out.position[2] += a_drive.rise * along / a_drive.length;
			return out;
		}
		const float turned = Gone(a_drive.speed, a_seconds) / a_drive.length;
		const float heading = a_start.heading + turned;
		// Its middle is a radius to the right of the start.
		out.position[0] += a_drive.length * (c - std::cos(heading));
		out.position[1] += a_drive.length * (std::sin(heading) - s);
		out.heading = std::remainder(heading, 6.283185307f);
		return out;
	}
}
