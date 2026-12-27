// The set path of the solid test model (src/game/SolidPath.h, a dev command on a branch that is never released).

#include "Test.h"

#include "game/PlacingRules.h"
#include "game/SolidPath.h"

using namespace SolidPath;

namespace
{
	constexpr float FRAME = 1.0f / 60.0f;

	bool Near(float a_a, float a_b, float a_off = 0.5f) { return std::abs(a_a - a_b) <= a_off; }
}

TEST("solid path: it never jumps, never goes faster than told, and a line comes back to where it began")
{
	for (const float kmh : { 10.0f, 60.0f, 100.0f, 264.0f }) {
		for (const auto kind : { Kind::kLine, Kind::kCircle }) {
			const Path path{ kind, 1000.0f, -2000.0f, 0.7f, kind == Kind::kLine ? 5000.0f : 1500.0f, kmh * UNITS_PER_KMH };
			REQUIRE(Valid(path));
			auto  was = SpotAt(path, 0.0f);
			auto  before = At(path, 0.0f);
			float most = 0.0f;
			for (float time = FRAME; time < 60.0f; time += FRAME) {
				const auto along = At(path, time);
				const auto spot = SpotAt(path, along.way);
				CHECK(std::hypot(spot.x - was.x, spot.y - was.y) <= path.speed * FRAME * 1.02f + 0.05f);
				CHECK(std::abs(along.speed - before.speed) <= ACCELERATION * FRAME * 1.05f + 0.5f);
				CHECK(kind == Kind::kCircle || (along.way >= -0.01f && along.way <= path.size + 0.01f));
				most = std::max(most, std::abs(along.speed));
				was = spot;
				before = along;
			}
			CHECK(most <= path.speed * 1.001f);
			if (kind == Kind::kLine) {
				const float round = 2.0f * (LegTime(path.size, path.speed) + REST);
				CHECK(Near(At(path, round / 2.0f - REST / 2.0f).way, path.size));
				CHECK(Near(At(path, round - REST / 2.0f).way, 0.0f));
			}
		}
	}
}

TEST("solid path: a circle turns right, the model faces the way it goes, and one round ends where it began")
{
	const Path path{ Kind::kCircle, 0.0f, 0.0f, 0.0f, 1000.0f, 500.0f };
	const auto quarter = SpotAt(path, path.Length() / 4.0f);
	CHECK(Near(quarter.x, 1000.0f));
	CHECK(Near(quarter.y, 1000.0f));
	CHECK(Near(quarter.heading, std::numbers::pi_v<float> / 2.0f, 0.001f));
	const auto round = SpotAt(path, path.Length());
	CHECK(Near(round.x, 0.0f));
	CHECK(Near(round.y, 0.0f));
}

TEST("solid path: it follows the ground, nose up on a rise, as the game's turns have it")
{
	const Path         path{ Kind::kLine, 0.0f, 0.0f, 0.0f, 2000.0f, 500.0f };
	std::vector<float> ground(Looks(path));
	for (std::size_t i = 0; i < ground.size(); ++i) {
		ground[i] = WayOf(path, i) * 0.1f;
	}
	CHECK(WayOf(path, ground.size() - 1) >= path.size + HALF_BASE);
	const auto pose = PoseAt(path, ground, LegTime(path.size, path.speed) / 2.0f);
	CHECK(Near(pose.position[1], 1000.0f, 1.0f));
	CHECK(Near(pose.position[2], 100.0f, 1.0f));
	const auto turn = PlacingRules::MatrixOf(pose.angles);  // what is ahead of the model: the middle column
	CHECK(Near(turn[2][1] / turn[1][1], 0.1f, 0.001f));

	const Path east{ Kind::kLine, 0.0f, 0.0f, std::numbers::pi_v<float> / 2.0f, 2000.0f, 500.0f };
	const auto facing = PlacingRules::MatrixOf(PoseAt(east, ground, 0.0f).angles);
	CHECK(facing[0][1] > 0.99f);
	CHECK(Near(SpotAt(east, 100.0f).x, 100.0f));

	std::vector<float> step(Looks(path), 0.0f);
	step[10] = 100.0f;
	Smooth(path, step);
	CHECK(*std::ranges::max_element(step) < 25.0f);
}

TEST("solid path: parked it stands still on its ground, and only a sane path is taken")
{
	const Path parked{ .x = 5.0f, .y = 6.0f, .heading = 1.0f };
	CHECK(Valid(parked));
	const std::vector<float> ground(Looks(parked), 42.0f);
	CHECK(ground.size() >= 2);
	const auto pose = PoseAt(parked, ground, 100.0f);
	CHECK((pose.position == std::array{ 5.0f, 6.0f, 42.0f }));
	CHECK(pose.speed == 0.0f);
	CHECK((!Valid({ Kind::kLine, 0.0f, 0.0f, 0.0f, 100.0f, 500.0f })));
	CHECK((!Valid({ Kind::kLine, 0.0f, 0.0f, 0.0f, 20000.0f, 500.0f })));
	CHECK((!Valid({ Kind::kCircle, 0.0f, 0.0f, 0.0f, 5000.0f, 500.0f })));
	CHECK((!Valid({ Kind::kLine, 0.0f, 0.0f, 0.0f, 2000.0f, 0.0f })));
	CHECK((!Valid({ Kind::kLine, NAN, 0.0f, 0.0f, 2000.0f, 500.0f })));

	const Pose east{ { 100.0f, 0.0f, 10.0f }, { 0.0f, 0.0f, std::numbers::pi_v<float> / 2.0f }, 0.0f };
	const auto from = Within(east, { 150.0f, -20.0f, 60.0f });  // 50 ahead, 20 to the right, 50 up
	CHECK(Near(from[0], 20.0f));
	CHECK(Near(from[1], 50.0f));
	CHECK(Near(from[2], 50.0f));
}
