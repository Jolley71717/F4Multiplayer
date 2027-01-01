// The passenger seats of a friend's vehicle (src/game/VehicleSeats.h): the mod's own list of them, which one is taken, and the ride.
#include "Test.h"

#include "game/VehicleSeats.h"

#include <array>
#include <numbers>
#include <string>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using namespace VehicleSeats;
	using Do = Ride::Do;
	using Phase = Ride::Phase;

	const Clock::time_point T0 = Clock::time_point{} + 1h;

	// In the mod's form, with made-up vehicles and numbers.
	constexpr std::string_view CAR = R"({
  "version": 1,
  "vehicles": {
    "Cars.esp|00080A": { "enclosed": true, "links": [ {"node": "A", "target": null} ], "health": 8e2,
      "seats": [ { "marker": "DriverSeat", "offset": [-0.5, 0.0, 0.25] },
        { "marker": "PassengerSeat", "offset": [0.5, 0.0, 0.25], "footrest": { "left": [1, 2, 3] } },
        { "offset": [0.5, -1, 0.25], "facing_deg": -90 },
        { "offset": [-0.5, -1, 0.25], "faces_back": true },
        { "offset": [0, -2, 0.25], "stand": 22.4 } ] },
    "Cars.esp|00080B": { "health": 1 },
    "Cars.esp|00080C": { "seats": [ { "offset": [0, 0, 0] } ] }
  }
})";

	bool Near(float a_one, float a_other) { return std::fabs(a_one - a_other) < 0.01f; }
}

TEST("vehicle seats: the mod's list gives the passengers' seats, without the driver's and the places one stands at")
{
	const auto kinds = Read(CAR);
	REQUIRE(kinds.size() == 1u);  // one has no seats, one has the driver's alone
	CHECK(kinds[0].plugin == "Cars.esp");
	CHECK(kinds[0].form == 0x80Au);
	const auto& seats = kinds[0].seats;
	REQUIRE(seats.size() == 3u);
	CHECK(seats[0].index == 1u);
	CHECK(Near(seats[0].at[0], 0.5f * UNITS));
	CHECK(Near(seats[0].at[2], 0.25f * UNITS));
	CHECK(seats[0].facing == 0.0f);
	CHECK(Near(seats[1].facing, -std::numbers::pi_v<float> / 2.0f));
	CHECK(Near(seats[2].facing, std::numbers::pi_v<float>));
	CHECK(Near(kinds[0].driver[0], -0.5f * UNITS));
	CHECK(Near(kinds[0].driver[2], 0.25f * UNITS));
}

TEST("vehicle seats: a passenger's hips belong over their seat as the driver's are over theirs, however the vehicle stands")
{
	const Vec seat{ -35.0f, -4.0f, 18.0f };
	const Vec hips{ 1.0f, 12.0f, 30.0f };
	for (const float heading : { 0.0f, 1.0f, -2.5f }) {
		// The driver is put 6 ahead of their seat, and the vehicle is told from where they are.
		const auto way = VehicleRules::Turned({ 35.0f, -2.0f, -18.0f }, heading);
		const auto over = HipsOver({ way, { 0.0f, 0.0f, heading } }, hips, seat);
		CHECK(Near(over[0], 1.0f));
		CHECK(Near(over[1], 18.0f));
		CHECK(Near(over[2], 30.0f));
		// Another driver of that kind, whose game told no hips, is put where this one's are.
		const auto from = HipsFrom({ way, { 0.0f, 0.0f, heading } }, over, seat);
		CHECK((Near(from[0], hips[0]) && Near(from[1], hips[1]) && Near(from[2], hips[2])));
	}
}

TEST("vehicle seats: a passenger is put up onto a motorcycle's seat, which is well over the place its mod names")
{
	// Measured in a game: the driver stands 16 behind and 31 over the place named, and sits 36 over that.
	const auto over = HipsOver({ { 0.0f, 16.0f, -31.0f }, {} }, { 0.0f, 0.0f, 36.0f }, {});
	VehicleRules::Shift rider, driver;
	for (int i = 0; i <= 20; ++i) {
		rider.Frame(over, Vec{ 0.0f, 0.0f, 36.0f }, T0 + i * 100ms, VehicleRules::RIDER_UP_MOST);
		driver.Frame(over, Vec{ 0.0f, 0.0f, 36.0f }, T0 + i * 100ms);
	}
	CHECK(Near(rider.Now()[1], -16.0f));
	CHECK(Near(rider.Now()[2], 31.0f));
	CHECK(Near(driver.Now()[2], 0.0f));
}

TEST("vehicle seats: the driver's seat is the marked one wherever it is in the list")
{
	const auto kinds = Read(R"({"vehicles":{"A.esp|1":{"seats":[{"offset":[1,0,0]},{"offset":[0,0,0],"marker":"DriverSeat"}]}}})");
	REQUIRE(kinds.size() == 1u);
	REQUIRE(kinds[0].seats.size() == 1u);
	CHECK(kinds[0].seats[0].index == 0u);
	CHECK(kinds[0].driver == Vec{});
}

TEST("vehicle seats: text that isn't such a file gives none")
{
	for (const std::string_view text : { "", "{", "[]", "{\"vehicles\":3}", "{\"vehicles\":{\"A.esp\":{\"seats\":[]}}}", "{\"vehicles\":{\"A.esp|zz\":{\"seats\":[{},{\"offset\":[1,0,0]}]}}}",
			 "{\"vehicles\":{\"A.esp|1\":{\"seats\":[{},{\"offset\":[1,0]}]}}}", "{\"vehicles\":{\"A.esp|1\":{\"seats\":[{},{\"offset\":[1e9,0,0]}]}}}", "{\"vehicles\":{}} x" }) {
		CHECK(Read(text).empty());
	}
	CHECK(Read(std::string(5000, '[')).empty());
	CHECK(Read("\xEF\xBB\xBF{ // a note\n\"vehicles\":{\"A.esp|1\":{\"seats\":[{},{\"offset\":[1,0,0]},]}}}").size() == 1u);
}

TEST("vehicle seats: the nearest free seat in reach is taken, one somebody has is passed over")
{
	const auto kinds = Read(CAR);
	REQUIRE(kinds.size() == 1u);
	const auto& seats = kinds[0].seats;
	const Pose  car{ { 1000.0f, 2000.0f, 50.0f }, { 0.0f, 0.0f, 0.0f } };
	const Vec   beside{ 1100.0f, 2000.0f, 50.0f };
	const auto  first = Nearest(seats, car, beside, {});
	REQUIRE(first != nullptr);
	CHECK(first->index == 1u);
	const std::vector<Vec> taken{ VehicleRide::At(car, first->at) };
	const auto             second = Nearest(seats, car, beside, taken);
	REQUIRE(second != nullptr);
	CHECK(second->index == 2u);
	CHECK(Nearest(seats, car, { 1600.0f, 2000.0f, 50.0f }, {}) == nullptr);   // too far
	CHECK(Nearest(seats, car, { 1100.0f, 2000.0f, 900.0f }, {}) == nullptr);  // on a bridge over it
	std::vector<Vec> all;
	for (const auto& seat : seats) {
		all.push_back(VehicleRide::At(car, seat.at));
	}
	CHECK(Nearest(seats, car, beside, all) == nullptr);
}

TEST("vehicle seats: who sits in one faces as the seat does, turned with the vehicle")
{
	const float quarter = std::numbers::pi_v<float> / 2.0f;
	const Pose  east{ {}, { 0.0f, 0.0f, quarter } };
	CHECK(Near(HeadingIn(Pose{}, 0.0f), 0.0f));
	CHECK(Near(HeadingIn(east, 0.0f), quarter));
	CHECK(Near(HeadingIn(east, -quarter), 0.0f));
}

TEST("vehicle seats: one gets out at the seat's own side first, clear of the vehicle")
{
	const VehicleRules::Box box{ { -80.0f, -200.0f, 0.0f }, { 80.0f, 200.0f, 120.0f } };
	const auto              right = WaysOut(box, { 35.0f, -10.0f, 18.0f });
	CHECK(right[0][0] > 80.0f);
	CHECK(right[1][0] < -80.0f);
	CHECK(right[0][1] == -10.0f);
	CHECK(WaysOut(box, { -35.0f, -10.0f, 18.0f })[0][0] < -80.0f);
}

TEST("vehicle seats: getting in, riding, and getting out with the button")
{
	Ride ride;
	CHECK(ride.Frame({ .there = true, .pressed = true }, T0) == Do::kNothing);
	ride.Begin(T0);
	CHECK(ride.Frame({ .there = true, .inAny = true }, T0 + 1s) == Do::kHold);
	CHECK(ride.Frame({ .there = true, .inChair = true, .inAny = true }, T0 + 2s) == Do::kHold);
	CHECK(ride.Now() == Phase::kRiding);
	CHECK(ride.Frame({ .there = true, .inChair = true, .inAny = true, .pressed = true, .may = false }, T0 + 3s) == Do::kHold);  // in a menu
	CHECK(ride.Frame({ .there = true, .inChair = true, .inAny = true, .pressed = true }, T0 + 4s) == Do::kRise);
	CHECK(ride.Frame({ .there = true, .inAny = true }, T0 + 5s) == Do::kHold);
	CHECK(ride.Frame({ .there = true }, T0 + 6s) == Do::kLeave);
	CHECK(!ride.Busy());
}

TEST("vehicle seats: nobody is left in the chair when the vehicle goes, or the sitting down or getting up never ends")
{
	Ride ride;
	ride.Begin(T0);
	CHECK(ride.Frame({ .there = true, .inChair = true, .inAny = true }, T0) == Do::kHold);
	CHECK(ride.Frame({ .there = false, .inChair = true, .inAny = true }, T0 + 1s) == Do::kHold);  // between two cells
	CHECK(ride.Frame({ .there = false, .inChair = true, .inAny = true }, T0 + 2s) == Do::kLeave);
	CHECK(!ride.Busy());

	ride.Begin(T0);
	CHECK(ride.Frame({ .there = true, .able = false }, T0) == Do::kDrop);  // down, or a load

	ride.Begin(T0);
	CHECK(ride.Frame({ .there = true }, T0 + Ride::SITS_WITHIN + 1ms) == Do::kDrop);

	ride.Begin(T0);
	static_cast<void>(ride.Frame({ .there = true, .inChair = true, .inAny = true }, T0));
	CHECK(ride.Frame({ .there = true, .inChair = true, .inAny = true, .pressed = true }, T0) == Do::kRise);
	CHECK(ride.Frame({ .there = true, .inChair = true, .inAny = true }, T0 + Ride::UP_WITHIN + 1ms) == Do::kLeave);

	ride.Begin(T0);
	static_cast<void>(ride.Frame({ .there = true, .inChair = true, .inAny = true }, T0));
	CHECK(ride.Frame({ .there = true }, T0 + 1s) == Do::kLeave);  // knocked out of it
}
