#include "Test.h"

#include "game/BodyFacing.h"
#include "game/ObjectShare.h"

#include <cmath>

// The facing and legs' Direction our states carry (src/game/BodyFacing.h, public issue #704): in third person our own, in
// first person what a third-person body would do with the camera's yaw and the way we go.
namespace
{
	constexpr float DT = 0.05f;  // a state every 50 ms (Session's SEND_INTERVAL)
	constexpr float DEG = BodyFacing::DEGREES;

	float Off(float a_from, float a_to)
	{
		return std::abs(BodyFacing::Between(a_from, a_to));
	}

	float TurnOff(float a_a, float a_b)
	{
		float d = std::abs(a_a - a_b);
		d -= std::floor(d);
		return d > 0.5f ? 1.0f - d : d;
	}

	// A state of a player looking along a_yaw, going a_speed u/s along a_way (radians), their graph's Direction the way
	// against the look (as the engine's own graph has it).
	BodyFacing::Input In(float a_yaw, float a_way, float a_speed, bool a_first, bool a_drawn, bool a_sprint = false)
	{
		BodyFacing::Input in;
		in.yaw = a_yaw;
		in.vx = std::sin(a_way) * a_speed;
		in.vy = std::cos(a_way) * a_speed;
		in.speed = a_speed;
		in.graphDirection = a_speed > 0.0f ? BodyFacing::WrapTurn((a_way - a_yaw) / BodyFacing::TURN) : 0.0f;
		in.firstPerson = a_first;
		in.weaponDrawn = a_drawn;
		in.sprinting = a_sprint;
		in.seconds = DT;
		return in;
	}

	// a_states of the same input; the largest turn of the heading from one state to the next (radians).
	BodyFacing::Output Run(BodyFacing::Body& a_body, const BodyFacing::Input& a_in, int a_states, float* a_largestStep = nullptr)
	{
		BodyFacing::Output out{};
		for (int i = 0; i < a_states; ++i) {
			const auto before = a_body.heading;
			out = a_body.Next(a_in);
			if (a_largestStep && before) {
				*a_largestStep = std::max(*a_largestStep, Off(*before, out.heading));
			}
		}
		return out;
	}
}

TEST("body facing: in third person our own heading and graph Direction go as they are")
{
	BodyFacing::Body body;
	for (const float yaw : { 0.0f, 1.0f, -2.5f, 6.0f }) {
		for (const float way : { 0.0f, 1.57f, 3.14f }) {
			for (const bool drawn : { false, true }) {
				const auto in = In(yaw, way, 373.0f, false, drawn);
				const auto out = body.Next(in);
				CHECK(out.heading == yaw);
				CHECK(out.direction == in.graphDirection);
				CHECK(!out.shaped);
			}
		}
	}
	// No graph Direction read: 0, as before.
	auto in = In(1.0f, 1.0f, 0.0f, false, false);
	in.graphDirection = -1.0f;
	CHECK(body.Next(in).direction == 0.0f);
}

TEST("body facing: first person, weapon out, the body faces the aim exactly, a flick too (the friend's arms and shots aim along it)")
{
	BodyFacing::Body body;
	Run(body, In(0.0f, 0.0f, 0.0f, true, true), 5);
	// Tracking at 40 degrees a second.
	float yaw = 0.0f;
	for (int i = 0; i < 40; ++i) {
		yaw += 40.0f * DEG * DT;
		const auto out = body.Next(In(yaw, 0.0f, 0.0f, true, true));
		CHECK(out.heading == yaw);
		CHECK(out.shaped);
	}
	// A 150 degree flick in one state: on it in that state (the friend's path turns it over the 50 ms to the next).
	yaw += 150.0f * DEG;
	CHECK(body.Next(In(yaw, 0.0f, 0.0f, true, true)).heading == yaw);
	// Moving, any way but a sprint.
	for (const float way : { 0.0f, 1.0f, 2.5f, 3.14f, -1.6f }) {
		yaw += 0.3f;
		CHECK(body.Next(In(yaw, way, 300.0f, true, true)).heading == yaw);
	}
}

TEST("body facing: first person, an object held, the body faces the look exactly, weapon away, moving any way, sprinting, standing")
{
	for (const bool drawn : { false, true }) {
		for (const bool sprint : { false, true }) {
			BodyFacing::Body body;
			// Running weapon away first, the body turned to the way it goes, 90 degrees off the look.
			Run(body, In(0.0f, 90.0f * DEG, 373.0f, true, drawn, sprint), 20);
			float yaw = 0.0f;
			for (int i = 0; i < 40; ++i) {
				yaw += (i % 7 == 3 ? 120.0f : 25.0f) * DEG;  // a flick now and then
				const float way = yaw + (i % 4) * 0.25f * BodyFacing::TURN + 0.3f;  // forward, right, back, left, a little off
				auto        in = In(yaw, way, i % 5 == 0 ? 0.0f : (sprint ? 520.0f : 300.0f), true, drawn, sprint);
				in.holding = true;
				const auto out = body.Next(in);
				CHECK(out.heading == yaw);
				CHECK(out.shaped);
			}
			// Held going one way, the legs go that way against the look (a strafe right here).
			for (int i = 0; i < 10; ++i) {
				auto in = In(yaw, yaw + 90.0f * DEG, 300.0f, true, drawn, false);
				in.holding = true;
				body.Next(in);
			}
			auto in = In(yaw, yaw + 90.0f * DEG, 300.0f, true, drawn, false);
			in.holding = true;
			CHECK(TurnOff(body.Next(in).direction, 0.25f) < 0.01f);
			// Let go, weapon away: back to the body's own ways, from the look (no snap the other way).
			const auto out = body.Next(In(yaw, yaw + 90.0f * DEG, 300.0f, true, false));
			CHECK(Off(out.heading, yaw) <= BodyFacing::BODY_TURN * DT + 0.001f);
		}
	}
}

TEST("body facing: holding or weapon out, leaving first person takes our heading at once")
{
	for (const bool holding : { false, true }) {
		BodyFacing::Body body;
		Run(body, In(0.0f, 90.0f * DEG, 300.0f, true, false), 20);  // first person, weapon away, faced 90 off the look
		auto in = In(1.0f, 90.0f * DEG, 300.0f, false, !holding);
		in.holding = holding;
		const auto out = body.Next(in);
		CHECK(out.heading == 1.0f);
		CHECK(!out.shaped);
	}
}

// The reviewer's case (PR 697): a friend carries a box in first person. Their game sends where it is in their hands in their
// yaw's frame (MovedObjects::Frame: ObjectShare::ToHolderFrame with data.angle.z, the camera's), and ours draws it in the
// stand-in's heading, which is the heading their states send (MovedObjects::DrawHeld). Whatever they do, the two are one
// frame, so the box is drawn where they hold it: weapon away moving sideways, looking up to 45 degrees aside standing,
// sprinting, flicking.
TEST("body facing: a carried object is drawn where its holder holds it, in every way they move and look")
{
	const ObjectShare::Vec3 feet{ 100.0f, -50.0f, 30.0f };
	const ObjectShare::Vec3 ahead{ 0.0f, 90.0f, 60.0f };  // 90 u ahead of the look, at chest height
	const ObjectShare::Vec3 angles{ 0.2f, -0.1f, 0.0f };
	struct Case
	{
		float way;  // degrees off the look
		float speed;
		bool  drawn;
		bool  sprint;
		float wander;  // degrees the look moves a state
	};
	const Case cases[] = {
		{ 90.0f, 300.0f, false, false, 0.0f },     // weapon away, sideways: the body would face the way, 90 off
		{ -60.0f, 300.0f, false, false, 0.0f },    // a diagonal back-left
		{ 0.0f, 0.0f, false, false, 8.0f },        // standing, the look wandering (the body would hold until 45 off)
		{ 30.0f, 520.0f, false, true, 0.0f },      // sprinting
		{ 0.0f, 0.0f, true, false, 140.0f },       // weapon out, flicking
		{ 180.0f, 236.0f, false, false, 3.0f },    // backing away
	};
	for (const auto& c : cases) {
		BodyFacing::Body body;
		Run(body, In(0.0f, c.way * DEG, c.speed, true, c.drawn, c.sprint), 10);  // empty-handed first: the body its own way
		float yaw = 0.0f;
		for (int i = 0; i < 30; ++i) {
			yaw += c.wander * DEG;
			auto in = In(yaw, yaw + c.way * DEG, c.speed, true, c.drawn, c.sprint);
			in.holding = true;
			const float sent = body.Next(in).heading;
			// Their game: the box in their hands, measured in their yaw's frame.
			const ObjectShare::Holder theirs{ .position = feet, .heading = yaw };
			const auto [world, worldAngles] = ObjectShare::FromHolderFrame({ .offset = ahead, .rotation = angles }, theirs);
			const auto relative = ObjectShare::ToHolderFrame(world, worldAngles, theirs);
			// Ours: drawn in the stand-in's heading, the one sent.
			const auto [here, hereAngles] = ObjectShare::FromHolderFrame(relative, { .position = feet, .heading = sent });
			CHECK(std::hypot(here[0] - world[0], here[1] - world[1], here[2] - world[2]) < 0.01f);
			CHECK(ObjectShare::Turned(hereAngles, worldAngles) < 0.001f);
		}
	}
}

TEST("body facing: first person, weapon out, the legs go the way it goes against the aim: strafes, backpedal, diagonals, never snapped")
{
	for (int deg = 0; deg < 360; deg += 10) {
		BodyFacing::Body body;
		const float      yaw = 0.7f;
		const auto       out = Run(body, In(yaw, yaw + deg * DEG, 300.0f, true, true), 20);
		CHECK(Off(out.heading, yaw) < 0.01f);
		CHECK(TurnOff(out.direction, deg / 360.0f) < 0.01f);
	}
}

TEST("body facing: first person, weapon away, running forward or to a side turns the body to run where it goes, eased")
{
	for (const float side : { 0.0f, 45.0f, 90.0f, -90.0f, -60.0f, 110.0f }) {
		BodyFacing::Body body;
		const float      yaw = 2.0f;
		Run(body, In(yaw, yaw, 0.0f, true, false), 3);
		const float way = yaw + side * DEG;
		float       largest = 0.0f;
		const auto  soon = Run(body, In(yaw, way, 373.0f, true, false), 8, &largest);  // 0.4 s
		CHECK(Off(soon.heading, way) < 5.0f * DEG);
		CHECK(TurnOff(soon.direction, 0.0f) < 5.0f / 360.0f);
		CHECK(largest <= BodyFacing::BODY_TURN * DT + 0.001f);
		const auto later = Run(body, In(yaw, way, 373.0f, true, false), 20);
		CHECK(Off(later.heading, way) < 0.5f * DEG);
	}
}

TEST("body facing: going back with the weapon out, the body faces the look and backpedals")
{
	for (const float back : { 180.0f, 150.0f, -150.0f, 140.0f }) {
		BodyFacing::Body body;
		const float      yaw = -1.0f;
		const auto       out = Run(body, In(yaw, yaw + back * DEG, 236.0f, true, true), 30);
		CHECK(Off(out.heading, yaw) < 0.5f * DEG);
		CHECK(TurnOff(out.direction, back / 360.0f) < 0.01f);
		CHECK(TurnOff(out.direction, 0.5f) <= 0.125f);
	}
}

TEST("body facing: going back with the weapon away, the body turns round and runs forward, never a forward run sliding back")
{
	// The weapon-away graph has no backward clip: a backpedal sent there was drawn as a forward run sliding back (the rig,
	// 2026-12-16). The game's own third-person body turns round, and so does this one, as fast as it does.
	for (const float back : { 180.0f, 150.0f, -150.0f, 140.0f }) {
		BodyFacing::Body body;
		const float      yaw = -1.0f;
		Run(body, In(yaw, yaw, 0.0f, true, false), 3);  // standing, facing the look
		float      largest = 0.0f;
		const auto out = Run(body, In(yaw, yaw + back * DEG, 236.0f, true, false), 30, &largest);
		CHECK(Off(out.heading, yaw + back * DEG) < 0.5f * DEG);
		CHECK(TurnOff(out.direction, 0.0f) < 0.01f);
		CHECK(largest <= BodyFacing::BODY_TURN * DT + 0.001f);
	}
}

TEST("body facing: a stick wavering either side of straight back, weapon away, keeps the body facing back, not turning round and back")
{
	BodyFacing::Body body;
	const float      yaw = 0.0f;
	Run(body, In(yaw, 180.0f * DEG, 300.0f, true, false), 30);
	REQUIRE(Off(*body.heading, 180.0f * DEG) < 2.0f * DEG);
	for (int i = 0; i < 60; ++i) {
		const auto out = body.Next(In(yaw, (i % 2 ? 170.0f : -170.0f) * DEG, 300.0f, true, false));
		CHECK(Off(out.heading, 180.0f * DEG) < 12.0f * DEG);
		CHECK(TurnOff(out.direction, 0.0f) < 0.05f);
	}
}

TEST("body facing: standing with the weapon away, the body keeps its facing while the look wanders, and turns to a look far off")
{
	BodyFacing::Body body;
	Run(body, In(0.0f, 0.0f, 0.0f, true, false), 3);
	for (int i = 0; i < 80; ++i) {
		const float look = 30.0f * DEG * std::sin(i * 0.3f);
		const auto  out = body.Next(In(look, 0.0f, 0.0f, true, false));
		CHECK(Off(out.heading, 0.0f) < 0.001f);
	}
	// Turned 90 degrees: the body follows, at no more than BODY_TURN, and ends on the look.
	float      largest = 0.0f;
	const auto out = Run(body, In(90.0f * DEG, 0.0f, 0.0f, true, false), 20, &largest);
	CHECK(largest <= BodyFacing::BODY_TURN * DT + 0.001f);
	CHECK(Off(out.heading, 90.0f * DEG) < BodyFacing::STAND_DONE);
	CHECK(TurnOff(out.direction, 0.0f) < 0.001f);
}

TEST("body facing: a sprint runs where it goes, weapon out too")
{
	BodyFacing::Body body;
	const auto       out = Run(body, In(0.0f, 30.0f * DEG, 500.0f, true, true, true), 20);
	CHECK(Off(out.heading, 30.0f * DEG) < 0.5f * DEG);
	CHECK(TurnOff(out.direction, 0.0f) < 0.01f);
}

TEST("body facing: switching camera mid-run neither snaps the body nor the legs")
{
	BodyFacing::Body body;
	// Third person, weapon away: the engine's body already faces the way (its yaw is the way).
	const float way = 1.2f;
	Run(body, In(way, way, 373.0f, false, false), 10);
	// To first person looking 60 degrees off the way: the body stays on the way it runs.
	const float look = way - 60.0f * DEG;
	auto        out = body.Next(In(look, way, 373.0f, true, false));
	CHECK(Off(out.heading, way) < 1.0f * DEG);
	out = Run(body, In(look, way, 373.0f, true, false), 10);
	CHECK(Off(out.heading, way) < 1.0f * DEG);
	// Back to third, where the engine's yaw is the look: turned there at no more than AIM_TURN, then ours exactly.
	float largest = 0.0f;
	out = Run(body, In(look, way, 373.0f, false, false), 3, &largest);
	CHECK(largest <= BodyFacing::AIM_TURN * DT + 0.001f);
	out = Run(body, In(look, way, 373.0f, false, false), 5);
	CHECK(out.heading == look);
	CHECK(!out.shaped);
}

TEST("body facing: a slow walk's way comes from the graph, a teleport's or a broken number's from nothing")
{
	BodyFacing::Body body;
	// 40 u/s: too slow for the way over the ground; the graph says a strafe right (weapon out).
	auto in = In(0.0f, 0.0f, 40.0f, true, true);
	in.vx = in.vy = 0.0f;
	in.graphDirection = 0.25f;
	const auto out = Run(body, in, 10);
	CHECK(TurnOff(out.direction, 0.25f) < 0.01f);
	// A broken yaw is not kept.
	const auto kept = body.heading;
	auto       bad = In(NAN, 0.0f, 300.0f, true, true);
	body.Next(bad);
	CHECK(body.heading == kept);
	auto badVelocity = In(0.0f, 0.0f, 300.0f, true, false);
	badVelocity.vx = INFINITY;
	CHECK(std::isfinite(body.Next(badVelocity).heading));
	CHECK(std::isfinite(body.vx));
}
