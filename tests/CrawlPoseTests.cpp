#include "Test.h"

#include "game/CrawlPose.h"
#include "game/DownRules.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

using namespace CrawlPose;

namespace
{
	constexpr float FRAME = 1.0f / 60.0f;

	// A grown human's bone lengths, about; every turn none, which is as good a pose to begin from as any.
	Bones Body()
	{
		Bones out;
		out[kCom].place = { 0, 0, 5 };
		const auto put = [&](std::size_t a_bone, float a_x, float a_y, float a_z) { out[a_bone].place = { a_x, a_y, a_z }; };
		put(kSpine1, 4, 0, 0);
		put(kSpine2, 9, 0, 0);
		put(kChest, 10, 0, 0);
		put(kNeck, 22, -4, 0);
		put(kHead, 8, 0, 0);
		for (const std::size_t arm : { kLeftCollar, kRightCollar }) {
			put(arm, 19, 0, arm == kLeftCollar ? 2.0f : -2.0f);
			put(arm + 1, 12, 0, 0);
			put(arm + 2, 18, 0, 0);
			put(arm + 3, 6, 0, 0);
			put(arm + 4, 6, 0, 0);
			put(arm + 5, 6, 0, 0);
		}
		for (const std::size_t leg : { kLeftThigh, kRightThigh }) {
			put(leg, 0, 0, leg == kLeftThigh ? 7.0f : -7.0f);
			put(leg + 1, 32, 0, 0);
			put(leg + 2, 32, 0, 0);
		}
		return out;
	}

	bool IsTurn(const Turn& a)
	{
		return std::fabs(ArmReach::Length(a.row[0]) - 1.0f) < 1e-3f && std::fabs(ArmReach::Length(a.row[1]) - 1.0f) < 1e-3f && std::fabs(ArmReach::Dot(a.row[0], a.row[1])) < 1e-3f &&
		       ArmReach::Dot(ArmReach::Cross(a.row[0], a.row[1]), a.row[2]) > 0.99f;
	}

	Bones Laid(float a_phase, float a_weight = 1.0f)
	{
		auto body = Body();
		CHECK(Lay(body, a_phase, a_weight));
		return InActor(body);
	}

	// The clock, a_seconds on.
	double Later(float a_seconds)
	{
		static double now = 0.0;
		return now += a_seconds;
	}

	// Moves north by a_speed for a_seconds.
	void Go(Motion& a_motion, float& a_y, float a_speed, float a_seconds, bool a_may = true)
	{
		for (float t = 0.0f; t < a_seconds; t += FRAME) {
			a_y += a_speed * FRAME;
			a_motion.Step({ .may = a_may, .y = a_y, .at = Later(FRAME) }, FRAME);
		}
	}
}

TEST("crawl pose: a turn is the same after a way through a quaternion, whichever part is the largest")
{
	for (const Quat quat : { Quat{ 0.9f, 0.1f, -0.3f, 0.2f }, Quat{ 0.1f, -0.9f, 0.3f, 0.2f }, Quat{ 0.1f, 0.2f, 0.9f, -0.3f }, Quat{ -0.1f, 0.2f, 0.3f, 0.9f } }) {
		const float length = std::sqrt(quat.x * quat.x + quat.y * quat.y + quat.z * quat.z + quat.w * quat.w);
		const auto  turn = TurnOf({ quat.x / length, quat.y / length, quat.z / length, quat.w / length });
		CHECK(IsTurn(turn));
		const auto again = TurnOf(QuatOf(turn));
		for (std::size_t i = 0; i < 3; ++i) {
			CHECK(ArmReach::Length(turn.row[i] - again.row[i]) < 1e-4f);
		}
	}
}

TEST("crawl pose: all of it shown, they lie flat along their way, head first and face down, over the ground")
{
	for (float phase = 0.0f; phase < 1.0f; phase += 0.02f) {
		const auto at = Laid(phase);
		CHECK(at[kHead].place.y > at[kChest].place.y + 20.0f);
		CHECK(at[kChest].place.y > at[kPelvis].place.y + 15.0f);
		CHECK(at[kLeftFoot].place.y < at[kPelvis].place.y - 20.0f);
		CHECK(at[kRightFoot].place.y < at[kPelvis].place.y - 20.0f);
		CHECK(at[kChest].turn.row[1].z < -0.8f);  // the front of the chest
		CHECK(at[kLeftHand].place.x < 0.0f);      // their own left
		CHECK(at[kRightHand].place.x > 0.0f);
		for (const auto& bone : at) {
			CHECK(IsTurn(bone.turn));
			CHECK(bone.place.z >= LOWEST - 0.01f);
			CHECK(bone.place.z < 45.0f);
		}
	}
}

TEST("crawl pose: a hand on the ground goes back as fast as the body goes forward")
{
	// The left one lies there from the round's start and the right one from its middle.
	for (const auto& [hand, from] : { std::pair{ kLeftHand, 0.02f }, std::pair{ kRightHand, 0.52f } }) {
		const float made = 0.4f * STRIDE;
		const float back = Laid(from)[hand].place.y - Laid(from + 0.4f)[hand].place.y;
		CHECK(std::fabs(back - made) < 5.0f);
	}
}

TEST("crawl pose: the round closes, and no joint jumps within it")
{
	auto before = Laid(0.0f);
	for (int i = 1; i <= 200; ++i) {
		const auto now = Laid(static_cast<float>(i) / 200.0f);
		for (std::size_t bone = 0; bone < kBones; ++bone) {
			CHECK(ArmReach::Length(now[bone].place - before[bone].place) < 2.5f);
		}
		before = now;
	}
}

TEST("crawl pose: bones keep their lengths, none of it is the game's pose, and on the way over nothing goes under the ground")
{
	const auto body = Body();
	auto       same = body;
	CHECK(!Lay(same, 0.3f, 0.0f));
	CHECK(same[kLeftThigh].turn.row[0].x == body[kLeftThigh].turn.row[0].x);
	for (float weight = 0.05f; weight <= 1.0f; weight += 0.05f) {
		auto laid = body;
		REQUIRE(Lay(laid, 0.3f, weight));
		for (std::size_t bone = kPelvis; bone < kBones; ++bone) {
			CHECK(ArmReach::Length(laid[bone].place - body[bone].place) == 0.0f);
		}
		for (const auto& bone : InActor(laid)) {
			CHECK(bone.place.z >= LOWEST * weight - 0.01f);
		}
	}
	// A skeleton without legs, or a place that is no number, is left alone.
	Bones none;
	CHECK(!Lay(none, 0.3f, 1.0f));
	auto lost = body;
	lost[kCom].place.x = NAN;
	CHECK(!Lay(lost, 0.3f, 0.5f));
}

TEST("crawl motion: it begins with moving, goes on by the way made, stays a moment and then ends")
{
	Motion motion;
	float  y = 0.0f;
	Go(motion, y, 0.0f, 1.0f);
	CHECK(motion.Weight() == 0.0f);
	Go(motion, y, DownRules::CRAWL_SPEED, 1.0f);
	CHECK(motion.Weight() == 1.0f);
	const float at = motion.Phase();
	const float from = y;
	Go(motion, y, DownRules::CRAWL_SPEED, 0.5f);
	CHECK(std::fabs(std::remainder(motion.Phase() - at - (y - from) / STRIDE, 1.0f)) < 0.01f);
	const float stopped = motion.Phase();
	Go(motion, y, 0.0f, STAYS - 0.5f);
	CHECK(motion.Weight() == 1.0f);
	CHECK(motion.Phase() == stopped);
	Go(motion, y, 0.0f, 0.5f + BACK + 0.6f);
	CHECK(motion.Weight() == 0.0f);
}

TEST("crawl motion: backward it goes the other way round, and a turn on the spot is crawled too")
{
	Motion motion;
	float  y = 0.0f;
	Go(motion, y, -DownRules::CRAWL_SPEED / 2.0f, 1.0f);
	CHECK(motion.Weight() == 1.0f);
	const float at = motion.Phase();
	Go(motion, y, -DownRules::CRAWL_SPEED / 2.0f, 0.2f);
	CHECK(std::remainder(motion.Phase() - at, 1.0f) < 0.0f);

	Motion turning;
	for (float heading = 0.0f; heading < 1.5f; heading += DownRules::CRAWL_TURN * FRAME) {
		turning.Step({ .may = true, .heading = heading, .at = Later(FRAME) }, FRAME);
	}
	CHECK(turning.Weight() > 0.5f);
}

TEST("crawl motion: helped up it lets go at once, and nothing shows while they may not crawl")
{
	Motion motion;
	float  y = 0.0f;
	Go(motion, y, DownRules::CRAWL_SPEED, 1.0f);
	const float phase = motion.Phase();
	Go(motion, y, DownRules::CRAWL_SPEED, LET_GO + 2.0f * FRAME, false);
	CHECK(motion.Weight() == 0.0f);
	CHECK(motion.Phase() == phase);

	Motion never;
	Go(never, y, DownRules::CRAWL_SPEED, 2.0f, false);
	CHECK(never.Weight() == 0.0f);
}

TEST("crawl motion: put somewhere else, carried along, settling into place or in a stopped game is no crawl")
{
	Motion motion;
	float  y = 0.0f;
	Go(motion, y, 0.0f, 0.5f);
	y += 5000.0f;
	Go(motion, y, 0.0f, 1.0f);
	CHECK(motion.Weight() == 0.0f);
	Go(motion, y, 300.0f, 1.0f);
	CHECK(motion.Weight() == 0.0f);
	Go(motion, y, 3.0f, 3.0f);
	CHECK(motion.Weight() == 0.0f);
	Go(motion, y, 30.0f, 0.05f);  // a unit and a half
	Go(motion, y, 0.0f, 1.0f);
	CHECK(motion.Weight() == 0.0f);

	Go(motion, y, DownRules::CRAWL_SPEED, 1.0f);
	const float phase = motion.Phase();
	for (int i = 0; i < 600; ++i) {
		motion.Step({ .may = true, .y = y, .at = Later(FRAME) }, 0.0f);
	}
	CHECK(motion.Weight() == 1.0f);
	CHECK(motion.Phase() == phase);
}

TEST("crawl pose: from sitting with the legs ahead their legs go round by the sides, and never stand up")
{
	// Sitting: the back upright, the legs along the ground ahead (the bones' own axes: CrawlPose.h's table has them).
	auto       sits = Body();
	const Turn upright{ { Vec{ 0, 0, 1 }, Vec{ 0, 1, 0 }, Vec{ -1, 0, 0 } } };
	const Turn ahead{ { Vec{ 0, 1, 0 }, Vec{ 0, 0, 1 }, Vec{ 1, 0, 0 } } };
	sits[kCom].turn = upright;
	for (const std::size_t thigh : { kLeftThigh, kRightThigh }) {
		sits[thigh].turn = ArmReach::LocalTurn(upright, ahead);
	}
	for (float phase = 0.0f; phase < 1.0f; phase += 0.125f) {
		auto before = InActor(sits);
		for (int i = 1; i <= 50; ++i) {
			auto laid = sits;
			REQUIRE(Lay(laid, phase, static_cast<float>(i) / 50.0f));
			const auto now = InActor(laid);
			CHECK(now[kPelvis].place.z < 45.0f);  // standing, it is at 69
			CHECK(now[kHead].place.z < 90.0f);    // ... and this at 121; on the knees it is about here
			for (std::size_t bone = 0; bone < kBones; ++bone) {
				CHECK(ArmReach::Length(now[bone].place - before[bone].place) < 9.0f);
			}
			before = now;
		}
	}
}

TEST("crawl motion: on uneven frames all of the way made is crawled, though each step is given the last frame's length")
{
	for (const auto& [quick, slow] : { std::pair{ 0.008f, 0.045f }, std::pair{ 0.008f, 0.030f }, std::pair{ 0.016f, 0.1f }, std::pair{ 0.004f, 0.2f } }) {
		for (const bool late : { false, true }) {  // the place, too, as of the frame before
			Motion motion;
			double at = 0.0;
			float  y = 0.0f;
			float  before = quick;
			float  phase = 0.0f;
			float  from = 0.0f;
			float  part = 0.0f;
			float  crawled = 0.0f;
			for (int i = 0; at < 4.0; ++i) {
				const float frame = i % 2 ? slow : quick;
				at += frame;
				y += DownRules::CRAWL_SPEED * (late ? before : frame);
				motion.Step({ .may = true, .y = y, .at = at }, before);
				before = frame;
				if (at > 2.0) {
					CHECK(motion.Weight() == 1.0f);
					if (from > 0.0f) {
						part = std::remainder(motion.Phase() - phase, 1.0f);
						crawled += part * STRIDE;
						CHECK(std::fabs(crawled - (y - from)) < 0.1f);
					} else {
						from = y;
					}
					phase = motion.Phase();
				}
			}
			CHECK(crawled > 70.0f);
		}
	}
}

TEST("crawl motion: carried along on uneven frames, or put a long way off, never begins a crawl")
{
	for (const float speed : { 130.0f, 200.0f, 600.0f }) {
		Motion motion;
		double at = 0.0;
		float  y = 0.0f;
		for (int i = 0; i < 200; ++i) {
			const float frame = i % 2 ? 0.045f : 0.008f;
			at += frame;
			y += i < 20 ? 0.0f : speed * frame;
			motion.Step({ .may = true, .y = y, .at = at }, i % 2 ? 0.008f : 0.045f);
			CHECK(motion.Weight() == 0.0f);
		}
	}
	// Not stepped for a while (their 3D was away), and somewhere else since.
	Motion motion;
	motion.Step({ .may = true }, FRAME);
	motion.Step({ .may = true, .y = 60.0f, .at = 5.0 }, FRAME);
	CHECK(motion.Speed() == 0.0f);
}

TEST("crawl motion: dead, knocked over or loaded it is gone at once, and a move begins it anew")
{
	Motion motion;
	float  y = 0.0f;
	Go(motion, y, DownRules::CRAWL_SPEED, 1.0f);
	CHECK(motion.Weight() == 1.0f);
	motion.End();
	CHECK(motion.Weight() == 0.0f);
	Go(motion, y, 0.0f, 0.5f);
	CHECK(motion.Weight() == 0.0f);
	Go(motion, y, DownRules::CRAWL_SPEED, 1.0f);
	CHECK(motion.Weight() == 1.0f);
}

TEST("crawl pose: taken out, a bone nothing wrote since is the game's again, and one the engine wrote stays")
{
	const auto was = Body();
	auto       laid = was;
	REQUIRE(Lay(laid, 0.3f, 0.35f));
	auto now = laid;
	now[kHead].turn = Twisted(1.0f);           // the engine's, since
	now[kCom].place = { 1.0f, 2.0f, 3.0f };  // ... and only the place of this one
	TakeOut(now, was, laid);
	const auto same = [](const Turn& a, const Turn& b) {
		return ArmReach::Length(a.row[0] - b.row[0]) == 0.0f && ArmReach::Length(a.row[1] - b.row[1]) == 0.0f && ArmReach::Length(a.row[2] - b.row[2]) == 0.0f;
	};
	for (std::size_t i = 0; i < kBones; ++i) {
		CHECK(same(now[i].turn, i == kHead ? Twisted(1.0f) : was[i].turn));
	}
	CHECK(now[kCom].place.x == 1.0f);

	now = laid;
	now[kCom].turn = Twisted(1.0f);
	TakeOut(now, was, laid);
	CHECK(same(now[kCom].turn, Twisted(1.0f)));
	CHECK(now[kCom].place.z == was[kCom].place.z);
}
