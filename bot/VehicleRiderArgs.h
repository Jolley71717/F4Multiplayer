#pragma once

// F4MPBot as somebody who stands on another player's vehicle (no game or network dependency: tests/VehicleRiderArgsTests.cpp).
//
//   --on-vehicle DRIVER:X:Y:Z   the bot rides on that player's vehicle (0: whoever drives one first), at that place in the vehicle's
//                               own axes (right, ahead, up), as a game tells it (Protocol::VehicleRide). Until one is driven it stays at
//                               --x --y --z
//
// It goes by the last state heard of the driver, as a real friend's game does, so it is a network trip behind. A vehicle left
// standing keeps its last place.

#include "Protocol.h"
#include "game/VehicleRide.h"

#include <charconv>
#include <optional>
#include <string_view>

namespace VehicleRiderArgs
{
	struct Rider
	{
		std::uint32_t        driver = 0;
		std::array<float, 3> at{};

		bool operator==(const Rider&) const = default;
	};

	inline std::optional<Rider> Parse(std::string_view a_text)
	{
		Rider      out;
		const auto next = [&](auto& a_value, bool a_last) {
			const auto colon = a_text.find(':');
			if ((colon == std::string_view::npos) != a_last) {
				return false;
			}
			const auto part = a_text.substr(0, colon);
			const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), a_value);
			a_text.remove_prefix(a_last ? a_text.size() : colon + 1);
			return !part.empty() && error == std::errc{} && end == part.data() + part.size();
		};
		if (!next(out.driver, false) || !next(out.at[0], false) || !next(out.at[1], false) || !next(out.at[2], true)) {
			return std::nullopt;
		}
		const Protocol::VehicleRide ride{ .driver = out.driver ? out.driver : 1, .at = out.at };
		return ride.Valid() ? std::optional{ out } : std::nullopt;
	}

	// Where the vehicle is, from what its driver's states say.
	class Seen
	{
	public:
		// a_from: whose state it is, out of everybody's.
		void Hear(std::uint32_t a_from, const Protocol::PlayerState& a_state, const Rider& a_rider)
		{
			if (!a_state.vehicle || (a_rider.driver != 0 && a_from != a_rider.driver) || (driver != 0 && a_from != driver)) {
				return;
			}
			driver = a_from;
			cell = a_state.cell;
			worldspace = a_state.worldspace;
			heading = a_state.heading;
			pose.rotation = a_state.vehicle->rotation;
			pose.position = { a_state.x + a_state.vehicle->offset[0], a_state.y + a_state.vehicle->offset[1], a_state.z + a_state.vehicle->offset[2] };
		}

		// Our own state while we ride. False: nobody's vehicle is known yet.
		[[nodiscard]] bool Ride(const Rider& a_rider, Protocol::PlayerState& a_state) const
		{
			if (driver == 0) {
				return false;
			}
			const auto at = VehicleRide::At(pose, a_rider.at);
			a_state.cell = cell;
			a_state.worldspace = worldspace;
			a_state.x = at[0];
			a_state.y = at[1];
			a_state.z = at[2];
			a_state.heading = heading;
			a_state.speed = 0.0f;
			a_state.moveMode = 0;
			a_state.ride = Protocol::VehicleRide{ driver, a_rider.at };
			return true;
		}

		[[nodiscard]] std::uint32_t Driver() const { return driver; }

	private:
		std::uint32_t      driver = 0;
		std::uint32_t      cell = 0;
		std::uint32_t      worldspace = 0;
		float              heading = 0.0f;
		VehicleRide::Pose  pose{};
	};
}
