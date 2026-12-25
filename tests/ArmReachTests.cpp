#include "Test.h"

#include "game/ArmReach.h"

#include <limits>
#include <numbers>
#include <random>
#include <vector>

using namespace ArmReach;

namespace
{
	Turn About(Vec a_axis, float a_angle)
	{
		a_axis = a_axis * (1.0f / Length(a_axis));
		Turn out;
		for (auto& row : out.row) {
			row = Around(a_axis, std::cos(a_angle), std::sin(a_angle), row);
		}
		return out;
	}

	bool Near(const Vec& a, const Vec& b, float a_by = 0.05f) { return Length(a - b) < a_by; }

	bool IsTurn(const Turn& a)
	{
		for (int i = 0; i < 3; ++i) {
			if (std::abs(Length(a.row[i]) - 1.0f) > 1e-3f || std::abs(Dot(a.row[i], a.row[(i + 1) % 3])) > 1e-3f) {
				return false;
			}
		}
		return Dot(Cross(a.row[0], a.row[1]), a.row[2]) > 0.99f;
	}

	// About a grown human's right arm, in the game's units: upper arm, three forearm bones, hand, each along its parent's x.
	std::vector<Bone> Arm()
	{
		return { { About({ 0, 1, 0 }, 0.4f), { 10, 0, 0 } }, { About({ 0, 0, 1 }, 0.5f), { 19, 0, 0 } }, { {}, { 6, 0, 0 } }, { About({ 1, 0, 0 }, 0.3f), { 6, 0, 0 } }, { About({ 0, 1, 0 }, -0.2f), { 6, 0, 0 } } };
	}
	const Bone ABOVE{ About({ 0.2f, 0.3f, 1 }, 1.1f), { 500, -300, 110 } };

	Vec HandOf(const std::vector<Bone>& a_arm, const Bone& a_above = ABOVE)
	{
		auto at = a_above;
		for (const auto& bone : a_arm) {
			at = Under(at, bone);
		}
		return at.place;
	}
	Vec Shoulder(const Bone& a_above = ABOVE) { return Under(a_above, Arm()[0]).place; }
}

TEST("arm reach: the hand comes to any place within the arm's length, and every bone keeps its length")
{
	std::mt19937                          rng{ 7 };
	std::uniform_real_distribution<float> any{ -1.0f, 1.0f };
	for (int i = 0; i < 2000; ++i) {
		Vec way{ any(rng), any(rng), any(rng) };
		if (Length(way) < 0.1f) {
			continue;
		}
		const auto target = Shoulder() + way * ((6.0f + 14.0f * (any(rng) + 1.0f)) / Length(way));
		auto       arm = Arm();
		const auto said = Pose(ABOVE, arm, 1, target);
		REQUIRE(said);
		CHECK(Near(*said, target));
		CHECK(Near(HandOf(arm), target));
		for (std::size_t bone = 0; bone < arm.size(); ++bone) {
			CHECK(IsTurn(arm[bone].turn));
			CHECK(Near(arm[bone].place, Arm()[bone].place, 1e-6f));  // turned, never pulled out
		}
	}
}

TEST("arm reach: a place too far away is pointed at with the arm all but straight")
{
	const auto target = Shoulder() + Vec{ 300, 40, 10 };
	auto       arm = Arm();
	const auto hand = Pose(ABOVE, arm, 1, target);
	REQUIRE(hand);
	const auto to = *hand - Shoulder();
	const auto way = target - Shoulder();
	CHECK(Dot(to, way) > 0.9999f * Length(to) * Length(way));
	CHECK(Length(to) > 35.0f && Length(to) < 37.0f);
}

TEST("arm reach: a place at the shoulder itself, or one that is no number, leaves the arm as it is")
{
	constexpr float NONE = std::numeric_limits<float>::quiet_NaN();
	constexpr float ENDLESS = std::numeric_limits<float>::infinity();
	for (const auto target : { Shoulder(), Vec{ NONE, 0, 0 }, Vec{ 0, ENDLESS, 0 }, Vec{ 1e30f, 1e30f, 0 } }) {
		auto arm = Arm();
		CHECK(!Pose(ABOVE, arm, 1, target));
		CHECK(Near(HandOf(arm), HandOf(Arm()), 1e-4f));
	}
	auto arm = Arm();
	CHECK(!Pose(ABOVE, arm, 0, Shoulder() + Vec{ 20, 0, 0 }));  // no elbow
	CHECK(!Pose(ABOVE, arm, 4, Shoulder() + Vec{ 20, 0, 0 }));  // the hand is none
}

TEST("arm reach: a straight arm bends downward, and one that hangs or is raised straight still bends")
{
	for (const auto way : { Vec{ 1, 0, 0 }, Vec{ 0, 0, 1 }, Vec{ 0, 0, -1 }, Vec{ 0, -1, 0 } }) {
		const auto reached = Reach({}, way * 19, way * 37, way * 25);
		REQUIRE(reached);
		CHECK(Near(reached->hand, way * 25, 1e-3f));
		CHECK(std::abs(Length(reached->elbow) - 19.0f) < 0.01f);
		CHECK(std::abs(Length(reached->hand - reached->elbow) - 18.0f) < 0.01f);
		if (way.z == 0.0f) {
			CHECK(reached->elbow.z < -1.0f);
		}
	}
}

TEST("arm reach: a hand moved a little moves the elbow a little")
{
	Vec last{};
	for (int i = 0; i <= 400; ++i) {  // out past the arm's length and across
		const auto reached = Reach({}, { 15, 0, -11 }, { 30, 0, -4 }, { 5.0f + i * 0.1f, 8.0f - i * 0.04f, 6 });
		REQUIRE(reached);
		if (i > 0) {
			CHECK(Length(reached->elbow - last) < 2.5f);
		}
		last = reached->elbow;
	}
}

TEST("arm reach: a scaled body reaches as far as its own arm")
{
	auto above = ABOVE;
	above.scale = 1.5f;
	const auto target = Shoulder(above) + Vec{ 40, 10, 5 };
	auto       arm = Arm();
	const auto hand = Pose(above, arm, 1, target);
	REQUIRE(hand);
	CHECK(Near(*hand, target));
}

TEST("arm reach: turning the opposite way round is a turn too")
{
	for (const auto from : { Vec{ 1, 0, 0 }, Vec{ 0, 0, 1 }, Vec{ 0, 0, -1 } }) {
		const auto turned = Swung({}, from, from * -1.0f);
		CHECK(IsTurn(turned));
		CHECK(Near(Out(turned, from), from * -1.0f, 1e-3f));
	}
}

TEST("arm reach: a pose comes in from where the animation has the hand")
{
	const auto arm = Arm();
	auto       hand = ABOVE;
	for (const auto& bone : arm) {
		hand = Under(hand, bone);
	}
	const Vec target = hand.place + Vec{ 6, -4, 8 };
	CHECK(Near(PartWay(ABOVE, arm, target, 0.0f), hand.place));
	CHECK(Near(PartWay(ABOVE, arm, target, 0.5f), hand.place + Vec{ 3, -2, 4 }));
	CHECK(Near(PartWay(ABOVE, arm, target, 1.0f), target));
}
