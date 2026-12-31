#pragma once

#include "Protocol.h"
#include "game/MotionPath.h"
#include "game/ObjectShare.h"
#include "game/PlacingRules.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

// A player who stands on a friend's vehicle (VehicleRules): on the roof of a car, in a pickup's bed, on a ferry's deck. Their body
// is carried by the engine, as on anything that moves under one's feet. But their place as they send it is where the vehicle was in
// their game, a network trip ago or two, and by then it is on: at 100 km/h they were drawn some 390 units behind it.
//
// So, as for a lift (PlatformRide), their state names what they stand on and where on it. A shown vehicle is no reference, so
// it goes by the number of its driver, and as it turns and tilts, their place is told in its own axes (Protocol::VehicleRide).
// Each game puts them there on the vehicle as it has it: on the copy it shows, on the mod's own one in the driver's game.
//
// The rider's game alone says whether they ride (Sender). The others draw what they are told (Placer), and ease from the vehicle
// to the rider's own place and back. No game code, so it can be tested (tests/VehicleRideTests.cpp).
namespace VehicleRide
{
	using Clock = std::chrono::steady_clock;
	using PlacingRules::Apart;
	using PlacingRules::Pose;
	using Vec = std::array<float, 3>;
	using namespace std::chrono_literals;

	// Off it for a moment (a hop, a bump at speed), they ride on for this long, while they stay this near their place on it.
	inline constexpr auto  HOLD = 2s;
	inline constexpr float HOLD_DRIFT = 256.0f;
	inline constexpr float EASE = 0.4f;    // seconds from the vehicle to their own place, or back
	inline constexpr float REACH = 256.0f;  // units their place on it may be from where they say they are, with it standing
	inline constexpr float REACH_FOR = 1.0f;  // ... and as far as it goes in this many seconds more: the delays between three games
	inline constexpr auto  FAST_FOR = 1500ms;  // it was this fast a moment ago: their own place comes later than it brakes
	inline constexpr auto  LOOK = 50ms;     // its speed is taken over at least this

	// A place in the world as one on a vehicle, in its own axes, and back.
	[[nodiscard]] inline Vec On(const Pose& a_vehicle, const Vec& a_at)
	{
		const auto turn = ObjectShare::FromAngles(a_vehicle.rotation);  // [axis]: where that axis of its own points
		Vec        out{};
		for (std::size_t axis = 0; axis < 3; ++axis) {
			for (std::size_t i = 0; i < 3; ++i) {
				out[axis] += turn[axis][i] * (a_at[i] - a_vehicle.position[i]);
			}
		}
		return out;
	}

	// A way told in its axes, in the world's.
	[[nodiscard]] inline Vec Turned(const Pose& a_vehicle, const Vec& a_way)
	{
		const auto turn = ObjectShare::FromAngles(a_vehicle.rotation);
		Vec        out{};
		for (std::size_t axis = 0; axis < 3; ++axis) {
			for (std::size_t i = 0; i < 3; ++i) {
				out[i] += turn[axis][i] * a_way[axis];
			}
		}
		return out;
	}

	[[nodiscard]] inline Vec At(const Pose& a_vehicle, const Vec& a_on)
	{
		auto out = Turned(a_vehicle, a_on);
		for (std::size_t i = 0; i < 3; ++i) {
			out[i] += a_vehicle.position[i];
		}
		return out;
	}

	[[nodiscard]] inline bool Finite(const Vec& a_at)
	{
		return std::ranges::all_of(a_at, [](float a_v) { return std::isfinite(a_v); });
	}
	[[nodiscard]] inline bool Finite(const Pose& a_pose) { return Finite(a_pose.position) && Finite(a_pose.rotation); }

	// What our state says of the vehicle our player stands on.
	class Sender
	{
	public:
		struct Said
		{
			Protocol::VehicleRide ride;
			// The way they went on it since the last state, in the world's axes; none on the first. Their own speed is from this: over
			// the ground they go as fast as the car, with their legs still.
			std::optional<Vec> walked;
		};

		// a_driver: whose vehicle is under their feet, 0 for none. a_elsewhere: they stand on something else. a_where: asked for where a
		// driver's vehicle is now, its solid body rather than its drawn one, as that is what they stand on; none when it isn't here.
		template <class Where>
		[[nodiscard]] std::optional<Said> Sample(std::uint32_t a_driver, bool a_elsewhere, Where&& a_where, const Vec& a_at, Clock::time_point a_now)
		{
			const auto driver = a_driver != 0 ? a_driver : a_elsewhere ? 0 : ride.driver;
			const std::optional<Pose> vehicle = driver != 0 ? a_where(driver) : std::nullopt;
			if (!vehicle) {
				Drop();
				return std::nullopt;
			}
			const Protocol::VehicleRide next{ driver, On(*vehicle, a_at) };
			if (a_driver != 0) {
				stood = next.at;
				stoodAt = a_now;
			}
			if (!next.Valid() || !(Apart(stood, next.at) <= HOLD_DRIFT) || a_now - stoodAt > HOLD) {
				Drop();
				return std::nullopt;
			}
			Said out{ .ride = next };
			if (ride.driver == driver) {
				out.walked = Turned(*vehicle, { next.at[0] - ride.at[0], next.at[1] - ride.at[1], next.at[2] - ride.at[2] });
			}
			ride = next;
			return out;
		}

		// They sit down, load, or leave the session.
		void Drop() { *this = {}; }

	private:
		Protocol::VehicleRide ride;  // the last said; driver 0: none
		Vec                   stood{};
		Clock::time_point     stoodAt{};
	};

	// Where a friend's stand-in goes while they ride, and for a moment after.
	class Placer
	{
	public:
		struct Facts
		{
			std::uint32_t                        cell = 0;  // the space their state has them in
			std::uint32_t                        worldspace = 0;
			Vec                                  told{};   // ... and where
			std::optional<Protocol::VehicleRide> ride;
			std::optional<Pose>                  vehicle;  // that vehicle as our game has it this frame, in that space
		};

		struct Spot
		{
			Vec   at{};
			bool  ours = false;    // put there by this, each frame: on the vehicle, or on the way from it or to it
			bool  onIt = false;    // on the vehicle, all the way
			float apart = 0.0f;  // from where they say they are to their place on it
		};

		[[nodiscard]] Spot Place(const Facts& a_facts, Clock::time_point a_now)
		{
			if (!seen || a_facts.cell != cell || a_facts.worldspace != worldspace) {
				*this = {};  // nothing to ease from in another space
				cell = a_facts.cell;
				worldspace = a_facts.worldspace;
			}
			const bool  fresh = !std::exchange(seen, true);
			const float seconds = fresh ? 0.0f : std::chrono::duration<float>(a_now - last).count();
			last = a_now;

			Spot               out{ .at = a_facts.told };
			std::uint32_t      on = 0;
			std::optional<Vec> want;
			if (a_facts.ride && a_facts.vehicle && Finite(*a_facts.vehicle) && Finite(a_facts.told)) {
				Watch(a_facts.ride->driver, a_facts.vehicle->position, a_now);
				const auto spot = At(*a_facts.vehicle, a_facts.ride->at);
				out.apart = Apart(spot, a_facts.told);
				if (out.apart <= REACH + fast * REACH_FOR) {
					on = a_facts.ride->driver;
					want = Vec{ spot[0] - a_facts.told[0], spot[1] - a_facts.told[1], spot[2] - a_facts.told[2] };
				}
			} else {
				watched = 0;
			}
			if (on != driver) {
				driver = on;
				from = off;
				gone = fresh ? 1.0f : 0.0f;
			}
			gone = std::clamp(gone + (std::max)(seconds, 0.0f) / EASE, 0.0f, 1.0f);
			if (!want && gone >= 1.0f) {
				off = {};
				return out;
			}
			for (std::size_t i = 0; i < 3; ++i) {
				off[i] = std::lerp(from[i], want ? (*want)[i] : 0.0f, gone);
				out.at[i] += off[i];
			}
			out.ours = true;
			out.onIt = want && gone >= 1.0f;
			return out;
		}

	private:
		// How fast the vehicle goes, the most of the last moments.
		void Watch(std::uint32_t a_driver, const Vec& a_at, Clock::time_point a_now)
		{
			if (watched != a_driver) {
				watched = a_driver;
				watchedAt = a_now;
				was = a_at;
				fast = 0.0f;
				return;
			}
			if (a_now - watchedAt < LOOK) {
				return;
			}
			const float way = Apart(was, a_at);
			const float speed = way < MotionPath::JUMP_DRIVEN ? way / std::chrono::duration<float>(a_now - watchedAt).count() : 0.0f;
			if (speed >= fast || a_now - fastAt > FAST_FOR) {
				fast = speed;
				fastAt = a_now;
			}
			was = a_at;
			watchedAt = a_now;
		}

		bool              seen = false;
		std::uint32_t     cell = 0;
		std::uint32_t     worldspace = 0;
		Clock::time_point last{};
		std::uint32_t     driver = 0;  // whose vehicle they are on, or on the way to; 0: their own place
		Vec               off{};       // what they were drawn from their own place by
		Vec               from{};      // ... as the way to where they go now began
		float             gone = 1.0f;  // of that way
		std::uint32_t     watched = 0;
		Clock::time_point watchedAt{};
		Vec               was{};
		float             fast = 0.0f;
		Clock::time_point fastAt{};
	};

	// In the driver's own game the rider's stand-in is on the mod's real vehicle, which it must not push, shake or slow. Two bodies of
	// one collision group don't touch, so while it rides the stand-in has the vehicle's; nothing is changed on the vehicle. Its own is
	// given back as the ride ends.
	class Through
	{
	public:
		// The group to give the stand-in now, or none: a change makes the engine redo its contacts, so only then. a_figure: the stand-in;
		// 0: none. a_vehicle: the group of the vehicle it rides on, 0 while it rides on none of ours or that has none. a_has: the
		// stand-in's now, 0 while it has no body.
		[[nodiscard]] std::optional<std::uint32_t> Next(std::uint32_t a_figure, std::uint32_t a_vehicle, std::uint32_t a_has)
		{
			if (a_figure != figure) {
				*this = {};  // another one: nothing of ours is on it
				figure = a_figure;
			}
			if (figure == 0 || a_has == 0) {
				return std::nullopt;
			}
			if (a_vehicle == 0) {
				const auto back = given != 0 && a_has == given ? own : 0;
				own = given = 0;
				tries = 0;
				return back != 0 ? std::optional{ back } : std::nullopt;
			}
			if (a_has == a_vehicle) {
				tries = 0;
				return std::nullopt;
			}
			if (a_vehicle != given) {
				tries = 0;
			}
			if (tries >= TRIES) {
				return std::nullopt;  // it isn't taken
			}
			if (a_has != given) {
				own = a_has;  // its own, or that of a body it got since
			}
			++tries;
			given = a_vehicle;
			return a_vehicle;
		}

		[[nodiscard]] bool On() const { return given != 0; }
		// It didn't take the group: the two would touch, so it may not be put on the vehicle.
		[[nodiscard]] bool Refused() const { return tries >= TRIES; }

		static constexpr int TRIES = 5;

	private:
		std::uint32_t figure = 0;
		std::uint32_t own = 0;
		std::uint32_t given = 0;
		int           tries = 0;
	};
}
