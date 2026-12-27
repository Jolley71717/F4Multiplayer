#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

// The set path a solid test model moves along (SolidModel, dev channel only, never in a release): a line there and back, or a
// circle, over ground looked up beforehand. Kept free of the game so it can be tested.
namespace SolidPath
{
	enum class Kind
	{
		kParked,
		kLine,    // forward to its end, a stop, backwards to its start, a stop
		kCircle,  // to the right, round and round
	};

	inline constexpr float UNITS_PER_KMH = 1000.0f / 3600.0f * 69.99125f;
	inline constexpr float ACCELERATION = 600.0f;  // units a second, each second: no jump in speed at either end
	inline constexpr float REST = 2.0f;            // s at each end of a line
	inline constexpr float STEP = 64.0f;           // between two looks at the ground
	inline constexpr float HALF_BASE = 128.0f;     // the ground is read this far before and behind the middle, for the slope
	inline constexpr float MAX_LENGTH = 12000.0f;  // of the whole way: what stays loaded around the player
	inline constexpr float MAX_KMH = 300.0f;

	struct Path
	{
		Kind  kind = Kind::kParked;
		float x = 0.0f;  // where it starts
		float y = 0.0f;
		float heading = 0.0f;  // radians, as the game has it: 0 is north (+Y), to the right from there
		float size = 0.0f;     // a line's length, a circle's radius
		float speed = 0.0f;    // units a second

		[[nodiscard]] float Length() const
		{
			return kind == Kind::kLine ? size : kind == Kind::kCircle ? size * 2.0f * std::numbers::pi_v<float> : 0.0f;
		}
	};

	[[nodiscard]] inline bool Valid(const Path& a_path)
	{
		if (!std::isfinite(a_path.x) || !std::isfinite(a_path.y) || !std::isfinite(a_path.heading)) {
			return false;
		}
		if (a_path.kind == Kind::kParked) {
			return true;
		}
		return a_path.size >= 4.0f * HALF_BASE && a_path.speed > 0.0f && a_path.speed <= MAX_KMH * UNITS_PER_KMH && a_path.Length() <= MAX_LENGTH;
	}

	struct Along
	{
		float way = 0.0f;    // from the start, along the path; a circle's goes on past a round
		float speed = 0.0f;  // backwards is below 0
	};

	// From standing to standing over a_length: up to speed, on, and down again; with too little room, up and at once down.
	[[nodiscard]] inline float LegTime(float a_length, float a_speed)
	{
		const float ramp = a_speed * a_speed / ACCELERATION;  // both ramps' way together
		return a_length >= ramp ? a_length / a_speed + a_speed / ACCELERATION : 2.0f * std::sqrt(a_length / ACCELERATION);
	}

	[[nodiscard]] inline Along Leg(float a_length, float a_speed, float a_time)
	{
		const float whole = LegTime(a_length, a_speed);
		const float time = std::clamp(a_time, 0.0f, whole);
		const float top = std::min(a_speed, std::sqrt(a_length * ACCELERATION));
		const float ramp = top / ACCELERATION;
		if (time < ramp) {
			return { 0.5f * ACCELERATION * time * time, ACCELERATION * time };
		}
		if (const float left = whole - time; left < ramp) {
			return { a_length - 0.5f * ACCELERATION * left * left, ACCELERATION * left };
		}
		return { 0.5f * top * ramp + top * (time - ramp), top };
	}

	// Where it is a_time seconds after it set off.
	[[nodiscard]] inline Along At(const Path& a_path, float a_time)
	{
		if (a_path.kind == Kind::kParked || a_time <= 0.0f) {
			return {};
		}
		if (a_path.kind == Kind::kCircle) {
			const float ramp = a_path.speed / ACCELERATION;
			return a_time < ramp ? Along{ 0.5f * ACCELERATION * a_time * a_time, ACCELERATION * a_time } :
			                       Along{ 0.5f * a_path.speed * ramp + a_path.speed * (a_time - ramp), a_path.speed };
		}
		const float leg = LegTime(a_path.size, a_path.speed);
		const float time = std::fmod(a_time, 2.0f * (leg + REST));
		if (time < leg + REST) {
			const auto there = Leg(a_path.size, a_path.speed, time);
			return { there.way, time < leg ? there.speed : 0.0f };
		}
		const auto back = Leg(a_path.size, a_path.speed, time - leg - REST);
		return { a_path.size - back.way, time < 2.0f * leg + REST ? -back.speed : 0.0f };
	}

	struct Spot
	{
		float x = 0.0f;
		float y = 0.0f;
		float heading = 0.0f;
	};

	[[nodiscard]] inline Spot SpotAt(const Path& a_path, float a_way)
	{
		const float forwardX = std::sin(a_path.heading);
		const float forwardY = std::cos(a_path.heading);
		if (a_path.kind != Kind::kCircle) {
			return { a_path.x + forwardX * a_way, a_path.y + forwardY * a_way, a_path.heading };
		}
		const float turned = std::fmod(a_way / a_path.size, 2.0f * std::numbers::pi_v<float>);
		const float ahead = a_path.size * std::sin(turned);
		const float right = a_path.size * (1.0f - std::cos(turned));
		return { a_path.x + forwardX * ahead + forwardY * right, a_path.y + forwardY * ahead - forwardX * right, a_path.heading + turned };
	}

	// The ways along the path the ground is looked up at, STEP apart: a line's from HALF_BASE before its start to as far past its
	// end (parked: the two ends of the model's own length), a circle's once round.
	[[nodiscard]] inline std::size_t Looks(const Path& a_path)
	{
		return a_path.kind == Kind::kCircle ? static_cast<std::size_t>(std::ceil(a_path.Length() / STEP)) :
		                                      static_cast<std::size_t>(std::ceil((a_path.Length() + 2.0f * HALF_BASE) / STEP)) + 1;
	}

	[[nodiscard]] inline float WayOf(const Path& a_path, std::size_t a_look)
	{
		return a_path.kind == Kind::kCircle ? a_path.Length() * static_cast<float>(a_look) / static_cast<float>(Looks(a_path)) : static_cast<float>(a_look) * STEP - HALF_BASE;
	}

	[[nodiscard]] inline float HeightAt(const Path& a_path, std::span<const float> a_ground, float a_way)
	{
		const auto count = a_ground.size();
		if (count == 0) {
			return 0.0f;
		}
		if (a_path.kind == Kind::kCircle) {
			const float length = a_path.Length();
			float       way = std::fmod(a_way, length);
			way = way < 0.0f ? way + length : way;
			const float at = way / length * static_cast<float>(count);
			const auto  first = std::min(static_cast<std::size_t>(at), count - 1);
			return std::lerp(a_ground[first], a_ground[(first + 1) % count], at - static_cast<float>(first));
		}
		const float at = std::clamp((a_way + HALF_BASE) / STEP, 0.0f, static_cast<float>(count - 1));
		const auto  first = std::min(static_cast<std::size_t>(at), count - 1);
		return std::lerp(a_ground[first], a_ground[std::min(first + 1, count - 1)], at - static_cast<float>(first));
	}

	struct Pose
	{
		std::array<float, 3> position{};
		std::array<float, 3> angles{};  // radians, as PlacingRules::MatrixOf takes them: X is the slope, looking down above 0
		float                speed = 0.0f;
	};

	[[nodiscard]] inline Pose PoseAt(const Path& a_path, std::span<const float> a_ground, float a_time)
	{
		const auto  along = At(a_path, a_time);
		const auto  spot = SpotAt(a_path, along.way);
		const float before = HeightAt(a_path, a_ground, along.way + HALF_BASE);
		const float behind = HeightAt(a_path, a_ground, along.way - HALF_BASE);
		return { { spot.x, spot.y, (before + behind) * 0.5f }, { -std::atan2(before - behind, 2.0f * HALF_BASE), 0.0f, spot.heading }, along.speed };
	}

	// The steps in the ground (a kerb, a crate the look met) made slopes: each look the middle of the five around it, twice.
	inline void Smooth(const Path& a_path, std::vector<float>& a_ground)
	{
		const auto count = static_cast<std::ptrdiff_t>(a_ground.size());
		for (int round = 0; round < 2 && count > 0; ++round) {
			const auto from = a_ground;
			for (std::ptrdiff_t i = 0; i < count; ++i) {
				float sum = 0.0f;
				for (std::ptrdiff_t j = i - 2; j <= i + 2; ++j) {
					const auto at = a_path.kind == Kind::kCircle ? (j % count + count) % count : std::clamp<std::ptrdiff_t>(j, 0, count - 1);
					sum += from[static_cast<std::size_t>(at)];
				}
				a_ground[static_cast<std::size_t>(i)] = sum / 5.0f;
			}
		}
	}

	// A place as the model has it: how far to its right, ahead of it and above it.
	[[nodiscard]] inline std::array<float, 3> Within(const Pose& a_pose, const std::array<float, 3>& a_at)
	{
		const float x = a_at[0] - a_pose.position[0];
		const float y = a_at[1] - a_pose.position[1];
		const float s = std::sin(a_pose.angles[2]);
		const float c = std::cos(a_pose.angles[2]);
		return { x * c - y * s, x * s + y * c, a_at[2] - a_pose.position[2] };
	}
}
