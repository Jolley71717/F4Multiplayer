// A player riding a lift's car (game/PlatformRide.h): what their state names, and where a friend's game places their stand-in
// from its own car.

#include "Test.h"

#include "game/PlatformRide.h"
#include "game/StateBuffer.h"

#include <algorithm>
#include <limits>

using namespace std::chrono_literals;

namespace
{
	using Clock = std::chrono::steady_clock;
	using PlatformRide::Body;

	constexpr std::uint32_t CAR = 0x00110372;

	PlatformRide::Support Car(float a_z, Body a_body = Body::kAnimated, const char* a_node = "ElevatorPlatform")
	{
		return { CAR, a_node, 100.0f, 200.0f, a_z, a_body };
	}

	Protocol::PlayerState On(float a_z, float a_pz = 0.0f)
	{
		Protocol::PlayerState state;
		state.x = 110.0f;
		state.y = 190.0f;
		state.z = a_z;
		state.platform = CAR;
		state.px = 10.0f;
		state.py = -10.0f;
		state.pz = a_pz;
		return state;
	}

	// A car's height: from a_from it goes a_travel (up or down) at a_speed, from a_leaves on.
	float Height(Clock::duration a_at, Clock::duration a_leaves, float a_from, float a_travel, float a_speed)
	{
		const float seconds = (std::max)(0.0f, std::chrono::duration<float>(a_at - a_leaves).count());
		const float gone = (std::min)(seconds * a_speed, std::fabs(a_travel));
		return a_from + (a_travel < 0 ? -gone : gone);
	}
}

TEST("PlatformRide: what is under the feet decides: animated always, a fixed thing while it moves, anything else never")
{
	CHECK(PlatformRide::BodyOf(2) == Body::kAnimated);
	CHECK(PlatformRide::BodyOf(1) == Body::kFixed);
	CHECK(PlatformRide::BodyOf(4) == Body::kOther);   // clutter
	CHECK(PlatformRide::BodyOf(8) == Body::kOther);   // a body
	CHECK(PlatformRide::BodyOf(30) == Body::kOther);  // a character's controller

	const auto           t0 = Clock::now();
	PlatformRide::Sender sender;
	CHECK(sender.Sample({}, 1, 2, 3, t0).ref == 0);
	CHECK(sender.Sample(Car(50), 110, 190, 55, t0).ref == CAR);
	CHECK(sender.Sample(Car(50), 110, 190, 55, t0).dz == 5.0f);
	CHECK(sender.Sample(Car(80, Body::kOther), 110, 190, 85, t0).ref == 0);

	PlatformRide::Sender fixed;
	CHECK(fixed.Sample(Car(50, Body::kFixed), 110, 190, 50, t0).ref == 0);
	CHECK(fixed.Sample(Car(52, Body::kFixed), 110, 190, 52, t0 + 33ms).ref == CAR);
	CHECK(fixed.Sample(Car(52, Body::kFixed), 110, 190, 52, t0 + 2s).ref == CAR);
	CHECK(fixed.Sample(Car(52, Body::kFixed), 110, 190, 52, t0 + 3s).ref == 0);
}

TEST("PlatformRide: a fixed thing that creeps is seen to move, and a step onto another is no movement")
{
	const auto           t0 = Clock::now();
	PlatformRide::Sender sender;
	bool                 named = false;
	for (int i = 0; i < 10; ++i) {
		named = sender.Sample(Car(50 + 0.2f * static_cast<float>(i), Body::kFixed), 110, 190, 50, t0 + i * 33ms).ref != 0;
	}
	CHECK(named);
	auto other = Car(500, Body::kFixed);
	other.ref = CAR + 1;
	CHECK(sender.Sample(other, 110, 190, 500, t0 + 400ms).ref == 0);
}

TEST("PlatformRide: a rider whose feet leave the car for a moment stays its rider, till they are off it for good")
{
	const auto           t0 = Clock::now();
	PlatformRide::Sender sender;
	auto                 car = Car(1000);
	CHECK(sender.Held(&car, 110, 190, 1000, t0).ref == 0);  // never stood on it
	REQUIRE(sender.Sample(car, 110, 190, 1000, t0).ref == CAR);

	// The car runs up at the quarry's speed while they stand on nothing, or touch a wall: named from where it is now.
	car.z = 1500;
	CHECK(sender.Sample({}, 110, 190, 1540, t0 + 500ms).ref == 0);
	const auto held = sender.Held(&car, 110, 190, 1540, t0 + 500ms);
	CHECK(held.ref == CAR);
	CHECK(held.node == "ElevatorPlatform");
	CHECK(held.dz == 40.0f);
	CHECK(sender.Sample(Car(1500, Body::kOther), 110, 190, 1540, t0 + 600ms).ref == 0);
	CHECK(sender.Held(&car, 110, 190, 1540, t0 + 600ms).ref == CAR);
	CHECK(sender.heldMost == 600ms);

	// Off it for longer than HOLD, and not taken up again by a later moment.
	CHECK(sender.Held(&car, 110, 190, 1540, t0 + PlatformRide::HOLD + 1ms).ref == 0);
	CHECK(sender.Held(&car, 110, 190, 1540, t0 + 10ms).ref == 0);

	// The car leaves without them, its 3D is gone, they sit down, or the place is no number: at once.
	const auto stand = [&] { REQUIRE(sender.Sample(Car(1000), 110, 190, 1000, t0).ref == CAR); };
	stand();
	car.z = 1000 + PlatformRide::HOLD_DRIFT + 1;
	CHECK(sender.Held(&car, 110, 190, 1000, t0 + 100ms).ref == 0);
	stand();
	CHECK(sender.Held(nullptr, 110, 190, 1000, t0 + 100ms).ref == 0);
	stand();
	sender.Drop();
	car.z = 1000;
	CHECK(sender.Held(&car, 110, 190, 1000, t0 + 100ms).ref == 0);
	stand();
	car.z = std::numeric_limits<float>::quiet_NaN();
	CHECK(sender.Held(&car, 110, 190, 1000, t0 + 100ms).ref == 0);
}

TEST("PlatformRide: a place that the protocol would refuse is never named")
{
	const auto           t0 = Clock::now();
	PlatformRide::Sender sender;
	CHECK(sender.Sample(Car(0), 100, 200, Protocol::PlayerState::MAX_PLATFORM_OFFSET + 1, t0).ref == 0);
	CHECK(sender.Sample(Car(std::numeric_limits<float>::quiet_NaN()), 100, 200, 0, t0).ref == 0);
	CHECK(sender.Sample(Car(0, Body::kAnimated, std::string(65, 'n').c_str()), 100, 200, 0, t0).ref == 0);
}

TEST("PlatformRide: the stand-in keeps its place on our car, up and down, whichever car leaves first; before, it went through the floor or the ceiling")
{
	const auto t0 = Clock::now();
	for (const float travel : { 3500.0f, -3500.0f }) {
		for (const auto ours : { 0ms, 1000ms }) {  // the friend pressed: theirs leaves at 500; or we did
			PlatformRide::Placer placer;
			float                worst = 0, before = 0;
			for (auto at = 0ms; at < 20s; at += 16ms) {
				const float theirZ = Height(at, 500ms, 1000, travel, 233);
				const float ourZ = Height(at, ours, 1000, travel, 233);
				const PlatformRide::Node node{ 100, 200, ourZ };
				const auto  spot = placer.Place(On(theirZ), &node, t0 + at);
				CHECK(spot.rode);
				worst = (std::max)(worst, std::fabs(spot.z - ourZ));
				before = (std::max)(before, std::fabs(theirZ - ourZ));
			}
			CHECK(worst < 0.01f);
			CHECK(before > 100.0f);
		}
	}
}

TEST("PlatformRide: far apart while our car is still on its way, the stand-in stays on it; apart with ours at rest, it goes where its player is")
{
	const auto           t0 = Clock::now();
	PlatformRide::Placer placer;
	for (auto at = 0ms; at < 10s; at += 16ms) {
		const PlatformRide::Node node{ 100, 200, 100.0f * std::chrono::duration<float>(at).count() };
		CHECK(placer.Place(On(node.z + 500), &node, t0 + at).rode);
	}
	const PlatformRide::Node still{ 100, 200, 1000 };
	bool                     rode = true;
	auto                     at = 10s + 0ms;
	for (; rode && at < 20s; at += 16ms) {
		rode = placer.Place(On(1500), &still, t0 + at).rode;
	}
	CHECK(!rode);
	CHECK(at > 13s);
	CHECK(at < 14s);
	CHECK(placer.Place(On(1500), &still, t0 + at).z == 1500.0f);
	CHECK(placer.Place(On(1010), &still, t0 + at).rode);  // together again
}

TEST("PlatformRide: with nothing named, no copy of it here, or one that is somewhere else, the stand-in goes where its player reports being")
{
	const auto               t0 = Clock::now();
	const PlatformRide::Node node{ 100, 200, 1000 };
	const PlatformRide::Node away{ 100, 200, 5000 };
	const PlatformRide::Node broken{ 100, 200, std::numeric_limits<float>::quiet_NaN() };
	PlatformRide::Placer     placer;
	CHECK(!placer.Place({}, &node, t0).rode);
	for (const PlatformRide::Node* no : { static_cast<const PlatformRide::Node*>(nullptr), &away, &broken }) {
		const auto spot = placer.Place(On(1000), no, t0);
		CHECK(!spot.rode);
		CHECK(spot.x == 110.0f);
		CHECK(spot.z == 1000.0f);
	}
}

TEST("PlatformRide: between two states the place on the car blends on the same car, and is the newer one's on another")
{
	const auto t0 = Clock::now();
	for (const bool same : { true, false }) {
		StateBuffer::Buffer buffer;
		for (std::uint32_t i = 1; i <= 8; ++i) {
			auto state = On(1000, 10.0f * static_cast<float>(i));
			state.sequence = i;
			state.platform = same ? CAR : CAR + i;
			state.sentMs = i * 50;
			buffer.Push(state, t0 + i * 50ms);
		}
		bool between = false;
		for (auto at = 200ms; at < 400ms; at += 7ms) {
			if (const auto sampled = buffer.Sample(t0 + at)) {
				const float tens = sampled->state.pz / 10.0f;
				between = between || std::fabs(tens - std::round(tens)) > 0.05f;
				if (!same) {
					CHECK(sampled->state.platform == CAR + static_cast<std::uint32_t>(std::lround(tens)));
				}
			}
		}
		CHECK(between == same);
	}
}
