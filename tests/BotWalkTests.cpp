#include "Test.h"

#include "../bot/RideArgs.h"
#include "../bot/WalkArgs.h"

#include <cmath>

// F4MPBot's circle, and what it wears and holds on it (bot/WalkArgs.h).

TEST("bot walk: round the circle by its speed, and still without a size")
{
	CHECK(std::abs(WalkArgs::Turn(2.0f, 150.0f, 300.0f) - 1.0f) < 0.0001f);
	CHECK(WalkArgs::Turn(2.0f, 0.0f, 300.0f) == 0.0f);
	CHECK(WalkArgs::Turn(2.0f, 0.0f, 0.0f) == 0.0f);
	CHECK(WalkArgs::Turn(2.0f, 150.0f, 0.0f) == 0.0f);
}

TEST("bot walk: a flight on a circle without a size or a speed is still a place")
{
	for (const auto& [radius, speed] : { std::pair{ 0.0f, 0.0f }, std::pair{ 0.0f, 150.0f }, std::pair{ 300.0f, 0.0f } }) {
		RideArgs::Flight flight;
		flight.radius = radius;
		flight.speed = speed;
		for (float at = 0.0f; at < 120.0f; at += 0.5f) {
			const auto where = RideArgs::Where(flight, at);
			CHECK(std::isfinite(where.x) && std::isfinite(where.y) && std::isfinite(where.z) && std::isfinite(where.heading) && std::isfinite(where.speed));
		}
	}
}

TEST("bot walk: what it wears is read from the line, all of it or none")
{
	CHECK((WalkArgs::ParseItems("1F16B") == std::vector<std::uint32_t>{ 0x1F16B }));
	CHECK((WalkArgs::ParseItems("0001F16B,4822") == std::vector<std::uint32_t>{ 0x1F16B, 0x4822 }));
	CHECK(!WalkArgs::ParseItems(""));
	CHECK(!WalkArgs::ParseItems("1F16B,"));
	CHECK(!WalkArgs::ParseItems("1F16B,gun"));
	CHECK(!WalkArgs::ParseItems("0"));
}

TEST("bot walk: its weapon is out and away in turns, and so is its crouch")
{
	CHECK(!WalkArgs::Out(3.0f, 0.0f));
	CHECK(WalkArgs::Out(3.0f, 10.0f));
	CHECK(!WalkArgs::Out(13.0f, 10.0f));
	CHECK(WalkArgs::Out(23.0f, 10.0f));
}
