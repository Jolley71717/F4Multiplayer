#pragma once

#include <cstdint>
#include <optional>
#include <utility>

// The mod's own vehicle that our player drives or left standing, and the friends' stand-ins. A stand-in is put where its friend's
// states say, through whatever is there, so one the vehicle had hit, or that was brought back across it, threw it into the air with
// our player in it. So as long as there is such a vehicle (Which), no body of any stand-in meets it, wherever that stands and
// whatever its friend does (Contact). No distance and no riding is asked: a stand-in is moved over any distance in one frame.
// Nothing of the vehicle is ever changed.
//
// No game code, so it can be tested (tests/OwnVehicleTests.cpp). VehicleModels does what it says.
namespace OwnVehicle
{
	// Which vehicle that is, by its reference. The last one told: from then on until it is gone from our world, driven or not.
	class Which
	{
	public:
		// a_seat: the one our player sits in while the physics moves it, or 0: a mod's vehicle is known by that before it has gone the way that
		// makes us tell of it. a_told: the one we tell the others of, or 0. a_there: asked whether a reference is still in our world.
		template <class There>
		[[nodiscard]] std::uint32_t Frame(std::uint32_t a_seat, std::uint32_t a_told, There&& a_there)
		{
			if (a_seat != 0) {
				ref = a_seat;
			} else if (a_told != told && a_told != 0) {
				ref = a_told;
			}
			told = a_told;
			if (ref != 0 && !a_there(ref)) {
				ref = 0;
			}
			if (ref == 0 && a_told != 0 && a_there(a_told)) {
				ref = a_told;
			}
			return ref;
		}

	private:
		std::uint32_t ref = 0;
		std::uint32_t told = 0;
	};

	// The collision group of one of a stand-in's bodies. Two bodies of one group don't touch, so it has the vehicle's while there is one.
	// Its own is given back after.
	class Through
	{
	public:
		// The group to give it now, or none: a change makes the engine redo its contacts, so only then. a_figure: the stand-in; 0: none.
		// a_vehicle: the group of our vehicle, 0 when it needs none. a_has: the body's now, 0 while there is none.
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

		// It didn't take the group: the two would touch.
		[[nodiscard]] bool Refused() const { return tries >= TRIES; }

		static constexpr int TRIES = 5;

	private:
		std::uint32_t figure = 0;
		std::uint32_t own = 0;
		std::uint32_t given = 0;
		int           tries = 0;
	};

	// What keeps one of a stand-in's bodies from meeting our vehicle: the vehicle's group, or its collision taken off.
	class Contact
	{
	public:
		static constexpr std::uint32_t OFF = 1u << 14;  // of a body's filter: it meets nothing

		enum class Want
		{
			kOwn,    // nothing of ours on it
			kGroup,  // the vehicle's group
			kOff     // no collision: the vehicle has no group, or the body has to keep its own (a driver's, whose vehicle has it too)
		};

		struct Do
		{
			std::optional<std::uint32_t> group;  // to be given now
			std::optional<bool>          off;    // the bit to be set now, or taken off

			[[nodiscard]] bool Any() const { return group || off; }
		};

		// a_filter: the body's now, or none while there is no body. Read anew each frame: the engine makes a new body with a filter of
		// its own.
		[[nodiscard]] Do Frame(std::uint32_t a_figure, Want a_want, std::uint32_t a_vehicle, const std::optional<std::uint32_t>& a_filter)
		{
			if (a_figure != figure) {
				figure = a_figure;
				ours = false;
			}
			if (!a_filter) {
				static_cast<void>(through.Next(a_figure, a_want == Want::kGroup ? a_vehicle : 0, 0));
				ours = false;
				return {};
			}
			const auto group = a_want == Want::kGroup ? a_vehicle : 0;
			const auto has = *a_filter >> 16;
			Do         out{ .group = through.Next(a_figure, group, has) };
			// (A body of group 0 can't be given another and its own back.)
			const bool off = a_want == Want::kOff || (a_want == Want::kGroup && (a_vehicle == 0 || has == 0 || through.Refused()));
			const bool is = (*a_filter & OFF) != 0;
			if (off && !is) {
				ours = true;
				out.off = true;
			} else if (!off && std::exchange(ours, false) && is) {
				out.off = false;
			}
			return out;
		}

	private:
		Through       through;
		std::uint32_t figure = 0;
		bool          ours = false;  // the bit is
	};
}
