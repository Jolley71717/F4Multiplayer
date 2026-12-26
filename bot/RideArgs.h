#pragma once

// F4MPBot's vertibird, read and flown (no game or network dependency: tests/RideArgsTests.cpp).
//
//   --ride BASEHEX[:SPAWNHEX]   the bot has a vertibird of that base north of --x --y --z (shared as a game shares one it made,
//                               under a spawn id, FFB07101 unless given), gets on at its door gun, flies it and gets off
//   --ride-alias QUESTHEX:N     ... and names it by that quest alias too, as a quest's flight is
//   --ride-loops N              how often it flies the circle (default 2)
//   --ride-height UNITS         how high (default 700); --radius and --speed are the circle's and the flight's
//   --ride-away UNITS           how far north of --x --y --z it stands at first, so it is not on top of who watches (default 900)
//
// The flight: PARKED on the ground with nobody aboard, BOARDED still on the ground, a climb, the circle, a descent to where
// it started, and PARKED again with nobody aboard.

#include "FrameArgs.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace RideArgs
{
	inline constexpr std::uint32_t DEFAULT_SPAWN_ID = 0xFFB07101;

	struct Ride
	{
		std::uint32_t base = 0;
		std::uint32_t spawnId = DEFAULT_SPAWN_ID;

		bool operator==(const Ride&) const = default;
	};

	inline std::optional<Ride> ParseRide(std::string_view a_text)
	{
		const auto colon = a_text.find(':');
		const auto base = FrameArgs::detail::Hex(a_text.substr(0, colon));
		if (!base) {
			return std::nullopt;
		}
		Ride ride{ .base = *base };
		if (colon != std::string_view::npos) {
			const auto spawn = FrameArgs::detail::Hex(a_text.substr(colon + 1));
			if (!spawn || !Protocol::IsSpawnRef(*spawn)) {
				return std::nullopt;
			}
			ride.spawnId = *spawn;
		}
		return ride;
	}

	struct Alias
	{
		std::uint32_t quest = 0;
		std::uint16_t alias = 0;

		bool operator==(const Alias&) const = default;
	};

	inline std::optional<Alias> ParseAlias(std::string_view a_text)
	{
		const auto colon = a_text.find(':');
		if (colon == std::string_view::npos) {
			return std::nullopt;
		}
		const auto quest = FrameArgs::detail::Hex(a_text.substr(0, colon));
		const auto number = a_text.substr(colon + 1);
		Alias      alias;
		const auto [end, ec] = std::from_chars(number.data(), number.data() + number.size(), alias.alias);
		if (!quest || ec != std::errc{} || end != number.data() + number.size()) {
			return std::nullopt;
		}
		alias.quest = *quest;
		return alias;
	}

	struct Flight
	{
		float radius = 1200.0f;
		float speed = 700.0f;  // units a second round the circle
		float height = 700.0f;
		float away = 900.0f;  // how far north of --x --y it stands and lands
		int   loops = 2;

		static constexpr float PARKED = 8.0f;   // seconds on the ground before anyone gets on (the copy loads meanwhile)
		static constexpr float BOARDED = 6.0f;  // aboard on the ground, before and after the flight
		static constexpr float CLIMB = 5.0f;    // up, and down again
		static constexpr float RAMP = 2.0f;     // to the full speed round the circle, and to a stop
	};

	struct At
	{
		float x = 0, y = 0, z = 0;  // off where it started
		float heading = 0;          // radians
		float speed = 0;            // across the ground
		bool  aboard = false;
		bool  flying = false;
		bool  over = false;  // landed again, everyone off
	};

	inline float Smooth(float a_t)
	{
		const float t = std::clamp(a_t, 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	// Seconds round the circle, the ramps with it: each covers half the way its time would at full speed.
	inline float CircleTime(const Flight& a_flight)
	{
		// Without a speed it hangs over its place for the ramps alone.
		const float round = a_flight.speed != 0.0f ? 2.0f * std::numbers::pi_v<float> * a_flight.radius * static_cast<float>(a_flight.loops) / a_flight.speed : 0.0f;
		return round + Flight::RAMP;
	}

	inline At Where(const Flight& a_flight, float a_seconds)
	{
		At          at;
		const float circle = CircleTime(a_flight);
		const float up = Flight::PARKED + Flight::BOARDED;
		const float round = up + Flight::CLIMB;
		const float down = round + circle;
		const float landed = down + Flight::CLIMB;
		at.aboard = a_seconds >= Flight::PARKED && a_seconds < landed + Flight::BOARDED;
		at.flying = a_seconds >= up && a_seconds < landed;
		at.over = a_seconds >= landed + Flight::BOARDED;
		at.z = a_flight.height * (Smooth((a_seconds - up) / Flight::CLIMB) - Smooth((a_seconds - down) / Flight::CLIMB));
		const float t = std::clamp(a_seconds - round, 0.0f, circle);
		float       way = 0.0f;
		if (t < Flight::RAMP) {
			way = a_flight.speed * t * t / (2.0f * Flight::RAMP);
			at.speed = a_flight.speed * t / Flight::RAMP;
		} else if (t <= circle - Flight::RAMP) {
			way = a_flight.speed * (t - Flight::RAMP / 2.0f);
			at.speed = a_flight.speed;
		} else {
			const float left = circle - t;
			way = a_flight.speed * (circle - Flight::RAMP) - a_flight.speed * left * left / (2.0f * Flight::RAMP);
			at.speed = a_flight.speed * left / Flight::RAMP;
		}
		const float angle = a_flight.radius != 0.0f ? way / a_flight.radius : 0.0f;
		at.x = a_flight.radius * std::sin(angle);
		at.y = a_flight.radius * (std::cos(angle) - 1.0f);
		at.heading = std::fmod(angle + std::numbers::pi_v<float> / 2.0f, 2.0f * std::numbers::pi_v<float>);
		return at;
	}
}
