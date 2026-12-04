#pragma once

#include "game/PingRules.h"

#include <cmath>
#include <cstddef>
#include <optional>
#include <span>

// Our E on a friend's stand-in, with a door behind it: the door is what was meant. The engine's activate pick stops at
// the first body under the crosshair, and a friend's stand-in is a body with nothing to open (Puppets: its activation is
// refused, and its rollover names the friend with no prompt). Two players going through a door together stand close and
// each sees the other's stand-in between them and the door, or overlapping their own body (a stand-in put closer than
// two bodies is walked through, RemotePlayers' let-through): the first E then did nothing. In the 0.25.0 door test 16 of
// 40 transits took 2 to 4 presses; on the rig (2026-12-04) 7 of the 19 presses that did nothing had activated the
// friend's stand-in (the rest a raider at the door, or nothing at all). So a press on a friend's stand-in goes on to the
// door along the same look, if one is within the engine's reach: every door (a load door, a plain one), whoever stands in
// front, any order. With it, all 9 such presses in the same test took their player through.
// Game-free, so the choice is tested (tests/PressPastTests.cpp).
namespace PressPast
{
	using Vec = PingRules::Vec;
	using Ray = PingRules::Ray;

	// The engine's activate reach from the player's eye (fActivatePickLength, 180 in 1.11.240), and what is allowed past
	// it: the reach is measured to the door's middle by the engine's pick, and here to its bound's near side, which a
	// wide double door's bound puts nearer than its panels.
	inline constexpr float ACTIVATE_REACH = 180.0f;
	inline constexpr float REACH_SLACK = 40.0f;
	// A door's world bound, as its 3D gives it. A bound smaller than this (a 3D not set up yet) is taken at this size.
	inline constexpr float MIN_RADIUS = 30.0f;
	// How far round the references are looked at (the eye's distance to a door's middle): reach, slack and a big bound.
	inline constexpr float SEARCH_RADIUS = 400.0f;

	struct Door
	{
		Vec   centre;
		float radius = 0.0f;
	};

	[[nodiscard]] inline float Dot(const Vec& a_a, const Vec& a_b) { return a_a.x * a_b.x + a_a.y * a_b.y + a_a.z * a_b.z; }
	[[nodiscard]] inline Vec   Minus(const Vec& a_a, const Vec& a_b) { return { a_a.x - a_b.x, a_a.y - a_b.y, a_a.z - a_b.z }; }

	// The door the look goes on to: of the doors whose bound the look's ray passes through ahead of its start, and whose
	// bound's near side is within reach of the eye (the player's, which the engine measures its reach from; the ray starts
	// at the camera, which in third person is behind it), the first along the ray. None: no door is meant.
	[[nodiscard]] inline std::optional<std::size_t> DoorAlong(const Ray& a_look, const Vec& a_eye, std::span<const Door> a_doors)
	{
		const float length = std::sqrt(Dot(a_look.direction, a_look.direction));
		if (!std::isfinite(length) || length < 1e-4f || !PingRules::IsFinite(a_look.from) || !PingRules::IsFinite(a_eye)) {
			return std::nullopt;
		}
		const Vec                  dir{ a_look.direction.x / length, a_look.direction.y / length, a_look.direction.z / length };
		std::optional<std::size_t> best;
		float                      bestAlong = 0.0f;
		for (std::size_t i = 0; i < a_doors.size(); ++i) {
			const auto& door = a_doors[i];
			if (!PingRules::IsFinite(door.centre) || !std::isfinite(door.radius)) {
				continue;
			}
			const float radius = door.radius < MIN_RADIUS ? MIN_RADIUS : door.radius;
			const Vec   to = Minus(door.centre, a_look.from);
			const float along = Dot(to, dir);
			if (along <= 0.0f) {
				continue;  // behind the camera
			}
			const float offSquared = Dot(to, to) - along * along;
			if (offSquared > radius * radius) {
				continue;  // the look passes beside it
			}
			const Vec   fromEye = Minus(door.centre, a_eye);
			const float eyeDistance = std::sqrt(Dot(fromEye, fromEye)) - radius;
			if (eyeDistance > ACTIVATE_REACH + REACH_SLACK) {
				continue;  // out of reach, as the engine's pick would find it
			}
			if (!best || along < bestAlong) {
				best = i;
				bestAlong = along;
			}
		}
		return best;
	}
}
