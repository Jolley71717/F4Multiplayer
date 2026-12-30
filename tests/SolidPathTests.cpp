// The path of the dev command solidtest (src/game/SolidPath.h).

#include "Test.h"

#include "game/SolidPath.h"

using namespace SolidPath;

namespace
{
	float Apart(const Pose& a_one, const Pose& a_other)
	{
		return std::hypot(a_one.position[0] - a_other.position[0], a_one.position[1] - a_other.position[1], a_one.position[2] - a_other.position[2]);
	}

	bool Near(float a_one, float a_other, float a_by) { return std::abs(a_one - a_other) <= a_by; }

	constexpr Pose START{ { 1000.0f, -2000.0f, 300.0f }, 0.7f };
}

TEST("solid path: a parked one stays, and so does one whose numbers make no path")
{
	CHECK(Apart(At(START, {}, 50.0f), START) == 0.0f);
	CHECK(Apart(At(START, { Kind::kLine, 0.0f, 100.0f }, 50.0f), START) == 0.0f);
	CHECK(Apart(At(START, { Kind::kCircle, 100.0f, 0.0f }, 50.0f), START) == 0.0f);
	CHECK(Apart(At(START, { Kind::kLine, NAN, 100.0f }, 50.0f), START) == 0.0f);
	CHECK(Apart(At(START, { Kind::kLine, 100.0f, 100.0f }, -1.0f), START) == 0.0f);
}

TEST("solid path: a line goes ahead to its far end, rests, and comes back facing the same way")
{
	const Drive drive{ Kind::kLine, 60.0f * UNITS_PER_KMH, 7000.0f, 200.0f };
	const Way   way{ drive.length, drive.speed };
	const auto  end = At(START, drive, way.seconds + 1.0f);
	CHECK(Near(end.position[0], START.position[0] + 7000.0f * std::sin(0.7f), 1.0f));
	CHECK(Near(end.position[1], START.position[1] + 7000.0f * std::cos(0.7f), 1.0f));
	CHECK(Near(end.position[2], 500.0f, 0.1f));
	CHECK(end.heading == START.heading);
	CHECK(Apart(At(START, drive, 2.0f * way.seconds + REST + 1.0f), START) < 1.0f);
}

TEST("solid path: at 10, 60 and 100 km/h it reaches that speed, never passes it, and never jumps")
{
	for (const float kmh : { 10.0f, 60.0f, 100.0f }) {
		for (const auto kind : { Kind::kLine, Kind::kCircle }) {
			const Drive drive{ kind, kmh * UNITS_PER_KMH, kind == Kind::kLine ? 14000.0f : 1500.0f };
			constexpr float FRAME = 1.0f / 60.0f;
			float           fastest = 0.0f;
			auto            last = At(START, drive, 0.0f);
			for (int i = 1; i < 60 * 120; ++i) {
				const auto now = At(START, drive, static_cast<float>(i) * FRAME);
				fastest = (std::max)(fastest, Apart(now, last) / FRAME);
				last = now;
			}
			CHECK(fastest > drive.speed * 0.97f);
			CHECK(fastest < drive.speed * 1.03f);
		}
	}
}

TEST("solid path: a line too short for its speed is driven slower, and to its end")
{
	const Drive drive{ Kind::kLine, 100.0f * UNITS_PER_KMH, 700.0f };
	const Way   way{ drive.length, drive.speed };
	CHECK(way.top < drive.speed);
	CHECK(Near(Apart(At(START, drive, way.seconds), START), 700.0f, 1.0f));
}

TEST("solid path: a circle turns right, faces the way it goes, and keeps its distance from the middle")
{
	const Drive drive{ Kind::kCircle, 30.0f * UNITS_PER_KMH, 1000.0f };
	const std::array<float, 2> middle{ START.position[0] + 1000.0f * std::cos(0.7f), START.position[1] - 1000.0f * std::sin(0.7f) };
	for (float t = 0.5f; t < 30.0f; t += 0.5f) {
		const auto now = At(START, drive, t);
		const auto next = At(START, drive, t + 0.01f);
		CHECK(Near(std::hypot(now.position[0] - middle[0], now.position[1] - middle[1]), 1000.0f, 1.0f));
		const float ahead = std::atan2(next.position[0] - now.position[0], next.position[1] - now.position[1]);
		CHECK(std::abs(std::remainder(ahead - now.heading, 6.283185307f)) < 0.05f);
	}
}
