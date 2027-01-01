#pragma once

#include "game/VehicleRide.h"
#include "game/VehicleRules.h"

#include <array>
#include <optional>
#include <string>

// Our player in a passenger seat of a friend's vehicle (VehicleSeats.h says which seat, when, and the steps). The vehicle as our game shows
// it is no furniture (VehicleModels), so they sit in an invisible chair of ours, which is there only for the ride. Each frame the
// chair goes where the seat is, they are put on it, and it is handed to the cell it is in, or it would go with the one it was made in.
// The use button gets them in and out. No save is made meanwhile. Main thread, but for HoldsSaves.
namespace PassengerSeat
{
	// The use button (ActivateHandler's button slot, chained). False: seats can't be taken.
	bool Install();

	// A driver's hips from where they are, when their game told none: where a driver's are in that kind (HipsIn). a_vehicle: as DriverSits.
	[[nodiscard]] std::optional<VehicleRide::Vec> DriverHips(std::uint32_t a_base, const VehicleRules::Pose& a_vehicle);

	// The button is ours now: it would take a seat, or gets them out of theirs. It gives nothing to the friend they look at. Any thread.
	[[nodiscard]] bool Offers();

	// Each frame, after VehicleModels::Frame.
	void Frame();

	// Our chair, or 0: no vehicle of a mod that our player drives, and no furniture a friend's game could find.
	[[nodiscard]] std::uint32_t Chair();

	// Where a passenger's hips are over their seat in a vehicle of that kind, in their own axes, or none while that isn't known: the last
	// driver's were over theirs (VehicleSeats::HipsOver).
	[[nodiscard]] std::optional<VehicleRide::Vec> HipsIn(std::uint32_t a_base);
	// Somebody drives one of that kind. a_vehicle: it, from where they are; a_hips: theirs, from there too, as they face, once told. Until
	// then (they drive in first person) they are taken to sit as one does in a chair.
	void DriverSits(std::uint32_t a_base, const VehicleRules::Pose& a_vehicle, const std::optional<VehicleRide::Vec>& a_hips);

	// The player in whose vehicle our player sits, or 0.
	[[nodiscard]] std::uint32_t RidesWith();

	// What our state says of the ride, or none while they sit in none.
	[[nodiscard]] std::optional<VehicleRide::Sender::Said> SayRide();

	// They are in a seat, or on the way in or out: no save now. Any thread.
	[[nodiscard]] bool HoldsSaves();

	// Before a save or a load: the chair goes. Maybe on the load's thread.
	void BeforeSaveOrLoad();

	// The session ends: they get out.
	void Release();

	// Dev (vehicleseat): "take", "leave", or nothing for what there is.
	[[nodiscard]] std::string Command(std::string_view a_args);
}
