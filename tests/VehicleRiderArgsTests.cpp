#include "Test.h"

#include "../bot/VehicleRiderArgs.h"

// F4MPBot standing on another player's vehicle: its flag, and the state it tells.
using namespace VehicleRiderArgs;

namespace
{
	Protocol::PlayerState Driving(float a_x, float a_turn)
	{
		Protocol::PlayerState state;
		state.worldspace = 0x3C;
		state.x = a_x;
		state.y = 20.0f;
		state.z = 5.0f;
		state.heading = a_turn;
		state.vehicle = Protocol::VehiclePose{ .offset = { 40.0f, 0.0f, -5.0f }, .rotation = { 0.0f, 0.0f, a_turn } };
		return state;
	}
}

TEST("bot on a vehicle: whose, and where on it")
{
	CHECK(Parse("2:0:-50:120.5") == (Rider{ .driver = 2, .at = { 0.0f, -50.0f, 120.5f } }));
	CHECK(Parse("0:1:2:3") == (Rider{ .driver = 0, .at = { 1.0f, 2.0f, 3.0f } }));
	for (const auto bad : { "", "2", "2:0:0", "2:0:0:", "2:0:0:1:4", "x:0:0:1", "2:0:0:99999", "2:0:0:nan" }) {
		CHECK(!Parse(bad));
	}
}

TEST("bot on a vehicle: it keeps its place on the first one driven, and where that was left")
{
	const Rider           rider{ .driver = 0, .at = { 0.0f, 100.0f, 50.0f } };
	Seen                  seen;
	Protocol::PlayerState ours;
	CHECK(!seen.Ride(rider, ours));
	CHECK(!ours.ride);
	seen.Hear(3, Protocol::PlayerState{}, rider);  // on foot
	CHECK(!seen.Ride(rider, ours));
	seen.Hear(2, Driving(1000.0f, 0.0f), rider);
	seen.Hear(3, Driving(5000.0f, 0.0f), rider);  // another's: not ours to change to
	REQUIRE(seen.Ride(rider, ours));
	CHECK(seen.Driver() == 2);
	CHECK(ours.worldspace == 0x3C);
	CHECK(std::abs(ours.x - 1040.0f) < 0.01f);
	CHECK(std::abs(ours.y - 120.0f) < 0.01f);
	CHECK(std::abs(ours.z - 50.0f) < 0.01f);
	CHECK((ours.ride == Protocol::VehicleRide{ .driver = 2, .at = rider.at }));
	// Turned a quarter: they turn with it, as far from its middle as before.
	seen.Hear(2, Driving(2000.0f, 1.5707963f), rider);
	REQUIRE(seen.Ride(rider, ours));
	CHECK(std::abs(std::abs(ours.x - 2040.0f) - 100.0f) < 0.01f);
	CHECK(std::abs(ours.y - 20.0f) < 0.01f);
	// The driver got out: it stands where it was.
	const auto before = ours.x;
	seen.Hear(2, Protocol::PlayerState{}, rider);
	REQUIRE(seen.Ride(rider, ours));
	CHECK(ours.x == before);
}
