#include "Test.h"

#include "../bot/RideArgs.h"

// F4MPBot's vertibird: its flags, and a flight without a jump in it.
using namespace RideArgs;

TEST("bot ride: the bird's base, and the id it is shared under")
{
	CHECK(ParseRide("00109488") == Ride{ .base = 0x00109488 });
	CHECK(ParseRide("00109488:FFB07102") == (Ride{ .base = 0x00109488, .spawnId = 0xFFB07102 }));
	CHECK(!ParseRide(""));
	CHECK(!ParseRide("bird"));
	CHECK(!ParseRide("00109488:"));
	CHECK(!ParseRide("00109488:00001234"));  // no spawn id
}

TEST("bot ride: the quest alias that holds it")
{
	CHECK(ParseAlias("0002BF21:7") == (Alias{ 0x0002BF21, 7 }));
	for (const auto bad : { "0002BF21", "0002BF21:", ":7", "0002BF21:x", "0002BF21:7 ", "0002BF21:70000" }) {
		CHECK(!ParseAlias(bad));
	}
}

TEST("bot ride: it flies without a jump, as fast as it says, and lands where it rose")
{
	const Flight flight;
	const float  step = 0.05f;
	auto         last = Where(flight, 0.0f);
	bool         flew = false;
	float        top = 0.0f;
	CHECK(!last.aboard);
	for (float t = step; !last.over; t += step) {
		REQUIRE(t < 300.0f);
		const auto  at = Where(flight, t);
		const float across = std::hypot(at.x - last.x, at.y - last.y);
		CHECK(across <= flight.speed * step * 1.05f);
		CHECK(std::abs(across / step - (at.speed + last.speed) / 2.0f) < 15.0f);
		CHECK(std::abs(at.z - last.z) <= flight.height / Flight::CLIMB * 1.6f * step);
		if (across > 5.0f) {  // it flies the way it faces
			CHECK(std::abs(std::sin(at.heading) * across - (at.x - last.x)) < across * 0.05f);
			CHECK(std::abs(std::cos(at.heading) * across - (at.y - last.y)) < across * 0.05f);
		}
		CHECK(!at.flying || at.aboard);
		flew |= at.flying;
		top = std::max(top, at.z);
		last = at;
	}
	CHECK(flew);
	CHECK(std::abs(top - flight.height) < 1.0f);
	CHECK(std::hypot(last.x, last.y) < 2.0f);
	CHECK(std::abs(last.z) < 0.01f);
	CHECK(!last.aboard);
}
