#include "Test.h"

#include "game/CrawlPose.h"
#include "game/DownRules.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <initializer_list>
#include <utility>

using namespace CrawlPose;

namespace
{
	constexpr float FRAME = 1.0f / 60.0f;

	// A grown human's bone lengths, about (tools/crawl-clip.py solves the clip for the same); every turn none, which is as
	// good a pose to begin from as any. Or with the arms, the legs and the back so many times as long.
	Bones Body(float a_arms = 1.0f, float a_legs = 1.0f, float a_back = 1.0f)
	{
		Bones out;
		out[kCom].place = { 0, 0, 5 };
		const auto put = [&](std::size_t a_bone, float a_x, float a_y, float a_z) { out[a_bone].place = { a_x, a_y, a_z }; };
		put(kSpine1, 4 * a_back, 0, 0);
		put(kSpine2, 9 * a_back, 0, 0);
		put(kChest, 10 * a_back, 0, 0);
		put(kNeck, 22 * a_back, -4, 0);
		put(kHead, 8, 0, 0);
		for (const std::size_t arm : { kLeftCollar, kRightCollar }) {
			put(arm, 19 * a_back, 0, arm == kLeftCollar ? 2.0f : -2.0f);
			put(arm + 1, 12, 0, 0);
			put(arm + 2, 18 * a_arms, 0, 0);
			put(arm + 3, 6 * a_arms, 0, 0);
			put(arm + 4, 6 * a_arms, 0, 0);
			put(arm + 5, 6 * a_arms, 0, 0);
		}
		for (const std::size_t leg : { kLeftThigh, kRightThigh }) {
			put(leg, 0, 0, leg == kLeftThigh ? 7.0f : -7.0f);
			put(leg + 1, 32 * a_legs, 0, 0);
			put(leg + 2, 32 * a_legs, 0, 0);
		}
		return out;
	}

	// Sitting: the back upright, the legs along the ground ahead (the bones' own axes: tools/crawl-clip.py has them).
	Bones Sitting()
	{
		auto       sits = Body();
		const Turn upright{ { Vec{ 0, 0, 1 }, Vec{ 0, 1, 0 }, Vec{ -1, 0, 0 } } };
		const Turn ahead{ { Vec{ 0, 1, 0 }, Vec{ 0, 0, 1 }, Vec{ 1, 0, 0 } } };
		sits[kCom].turn = upright;
		for (const std::size_t thigh : { kLeftThigh, kRightThigh }) {
			sits[thigh].turn = ArmReach::LocalTurn(upright, ahead);
		}
		return sits;
	}
	// ... or as a downed player may: leaning back on the hands, the knees a little bent and the toes up.
	Bones Slumped()
	{
		auto       sits = Body();
		const auto turn = [](Vec a_along, Vec a_front) {
			a_along = a_along * (1.0f / ArmReach::Length(a_along));
			a_front = a_front - a_along * ArmReach::Dot(a_front, a_along);
			a_front = a_front * (1.0f / ArmReach::Length(a_front));
			return Turn{ { a_along, a_front, ArmReach::Cross(a_along, a_front) } };
		};
		std::array<Turn, kBones> in;
		in[kCom] = in[kPelvis] = in[kSpine1] = turn({ 0, -0.2f, 1 }, { 0, 1, 0 });
		in[kSpine2] = in[kChest] = turn({ 0, 0.1f, 1 }, { 0, 1, 0 });
		in[kNeck] = in[kHead] = turn({ 0, 0.5f, 1 }, { 0, 1, 0 });
		for (const float side : { -1.0f, 1.0f }) {
			const std::size_t arm = side < 0.0f ? kLeftCollar : kRightCollar;
			const std::size_t leg = side < 0.0f ? kLeftThigh : kRightThigh;
			in[arm] = turn({ side * 0.88f, -0.25f, 0.41f }, { 0, 1, 0 });
			in[arm + 1] = turn({ side * 0.25f, -0.35f, -0.9f }, { 0, 1, 0 });
			in[arm + 2] = in[arm + 3] = in[arm + 4] = turn({ side * 0.1f, -0.1f, -1.0f }, { 0, 1, 0 });
			in[arm + 5] = turn({ side * 0.5f, -0.85f, 0.1f }, { 0, 0, 1 });
			in[leg] = turn({ side * 0.12f, 0.97f, 0.18f }, { 0, 0, 1 });
			in[leg + 1] = turn({ side * 0.05f, 0.93f, -0.36f }, { 0, 0, 1 });
			in[leg + 2] = turn({ side * 0.15f, 0.45f, 0.88f }, { 0, -1, 0.3f });
		}
		for (std::size_t i = 0; i < kBones; ++i) {
			sits[i].turn = JOINTS[i].parent == kBones ? in[i] : ArmReach::LocalTurn(in[JOINTS[i].parent], in[i]);
		}
		sits[kCom].place = { 0, -6, 8 };
		return sits;
	}

	// How far from a joint the skin is, about: what of a limb is over the ground is the joint's height less this.
	constexpr float PALM = 2.0f;     // under the wrist, the heel of the hand
	constexpr float KNEECAP = 4.0f;
	constexpr float INSTEP = 2.8f;   // under the ankle, with the top of the foot down
	constexpr float ELBOW = 2.9f;
	constexpr float BALL = 2.0f;     // of the foot, 11 along it
	constexpr float TOE = 1.2f;
	constexpr float KNUCKLE = 1.3f;  // 7.5 along the hand
	constexpr float FINGER = 0.8f;

	// The lowest of the fingers' skin, which are no bones of ours: three joints from the knuckles, each bent by a_bent toward the palm.
	float Fingers(const Bone& a_hand, float a_bent)
	{
		Vec   at = a_hand.place + a_hand.turn.row[0] * 7.5f;
		float lowest = at.z - KNUCKLE;
		float joint = 1.0f;
		for (const float length : { 3.4f, 2.3f, 1.8f }) {
			at = at + (a_hand.turn.row[0] * std::cos(a_bent * joint) - a_hand.turn.row[1] * std::sin(a_bent * joint)) * length;
			lowest = std::min(lowest, at.z - FINGER);
			joint += 1.0f;
		}
		return lowest;
	}
	// ... and of the toes', bent by a_bent toward the top of the foot, as they are standing.
	float Toes(const Bone& a_foot, float a_bent)
	{
		const Vec ball = a_foot.place + a_foot.turn.row[0] * 11.0f;
		const Vec end = ball + (a_foot.turn.row[0] * std::cos(a_bent) + a_foot.turn.row[1] * std::sin(a_bent)) * 5.0f;
		return std::min(ball.z - BALL, end.z - TOE);
	}
	// ... and of the arms and legs with them, the fingers bent by a_fingers and the toes by a_toes.
	float Limbs(const Bones& a_at, float a_fingers, float a_toes)
	{
		float lowest = 1000.0f;
		for (const std::size_t arm : { kLeftUpperArm, kRightUpperArm }) {
			lowest = std::min({ lowest, a_at[arm + 1].place.z - ELBOW, a_at[arm + 4].place.z - PALM, Fingers(a_at[arm + 4], a_fingers) });
		}
		for (const std::size_t leg : { kLeftThigh, kRightThigh }) {
			lowest = std::min({ lowest, a_at[leg + 1].place.z - KNEECAP, a_at[leg + 2].place.z - INSTEP, Toes(a_at[leg + 2], a_toes) });
		}
		return lowest;
	}

	// When a hand and a knee are set down, as tools/crawl-clip.py has it: each lies half a round, the left hand with the
	// right knee and the right hand with the left one, the knee a key ahead of the hand.
	struct Lies
	{
		std::size_t joint;
		float       from;  // of a round
		float       high;  // the joint, while it lies
	};
	constexpr float           KEY = 1.0f / CrawlClip::KEYS;
	const std::array<Lies, 4> LYING{ { { kLeftHand, 0.0f, CrawlClip::WRIST }, { kRightHand, 0.5f, CrawlClip::WRIST }, { kRightCalf, 1.0f - KEY, CrawlClip::KNEE },
		{ kLeftCalf, 0.5f - KEY, CrawlClip::KNEE } } };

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

TEST("crawl pose: all of it shown, they are on their hands and knees along their way, head first and face down")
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
		// The back about level and a thigh's length over the ground, the head over it and the face ahead and down.
		CHECK(at[kPelvis].place.z > 30.0f);
		CHECK(at[kPelvis].place.z < 40.0f);
		CHECK(std::fabs(at[kChest].place.z - at[kPelvis].place.z) < 6.0f);
		CHECK(at[kHead].place.z > at[kChest].place.z + 2.0f);
		CHECK(at[kHead].turn.row[1].y > 0.5f);
		CHECK(at[kHead].turn.row[1].z < 0.0f);
		for (const std::size_t arm : { kLeftUpperArm, kRightUpperArm }) {
			// The hand under the shoulder or a little ahead of or behind it, the arm bent but not folded, the elbow behind.
			const auto reach = at[arm + 4].place - at[arm].place;
			CHECK(reach.z < -27.0f);
			CHECK(std::hypot(reach.x, reach.y) < 17.0f);
			CHECK(ArmReach::Dot(at[arm].turn.row[0], at[arm + 1].turn.row[0]) > 0.0f);  // the elbow, by less than a right angle
			CHECK(ArmReach::Dot(at[arm + 1].turn.row[0], at[arm].turn.row[1]) > 0.3f);  // ... and the way an elbow bends
			CHECK(at[arm + 1].place.y < (at[arm].place.y + at[arm + 4].place.y) * 0.5f);
		}
		for (const std::size_t leg : { kLeftThigh, kRightThigh }) {
			// The knee under the hip or a little ahead of or behind it, the shin back along the ground, the top of the foot down.
			const auto thigh = at[leg + 1].place - at[leg].place;
			CHECK(thigh.z < -28.0f);
			CHECK(std::hypot(thigh.x, thigh.y) < 13.0f);
			CHECK(at[leg + 1].place.z < 7.0f);
			CHECK(at[leg + 2].place.z < 6.0f);
			CHECK(at[leg + 2].place.y < at[leg + 1].place.y - 30.0f);
			CHECK(at[leg + 2].turn.row[0].y < -0.9f);                                    // the foot points back
			CHECK(at[leg + 2].turn.row[1].z < -0.9f);                                    // ... its top down
			CHECK(ArmReach::Dot(at[leg + 1].turn.row[0], at[leg].turn.row[1]) < -0.8f);  // the knee bends back, never forward
			const float bend = ArmReach::Dot(at[leg].turn.row[0], at[leg + 1].turn.row[0]);
			CHECK(bend > -0.45f);  // between some 65 and 115 degrees
			CHECK(bend < 0.45f);
		}
		CHECK(at[kRightCalf].place.x - at[kLeftCalf].place.x > 12.0f);  // the knees apart
		for (const auto& bone : at) {
			CHECK(IsTurn(bone.turn));
			CHECK(bone.place.z >= LOWEST - 0.01f);
			CHECK(bone.place.z < 45.0f);
		}
	}
}

TEST("crawl pose: a hand or a knee on the ground lies there, neither sliding, floating nor sinking, as the body goes on")
{
	// The long arms and short legs are some other skeleton's: the clip is made for the first.
	for (const auto& body : { Body(), Body(1.1f, 0.92f, 1.05f), Body(0.93f, 1.08f, 0.95f) }) {
		const bool own = ArmReach::Length(body[kLeftCalf].place) == 32.0f;
		for (const auto& lies : LYING) {
			Vec first;
			for (int i = 0; i <= 64; ++i) {
				const float phase = lies.from + 0.5f * static_cast<float>(i) / 64.0f;
				auto        laid = body;
				REQUIRE(Lay(laid, phase, 1.0f));
				auto at = InActor(laid)[lies.joint].place;
				at.y += STRIDE * (phase - lies.from);  // where it is on the ground the body goes over
				if (i == 0) {
					first = at;
				}
				CHECK(std::fabs(at.z - lies.high) < 0.05f);
				// A wrist is put where the clip has it. A knee is where its thigh has it: on a longer or shorter one it goes a
				// little further or less far than the body does.
				const bool knee = lies.joint == kLeftCalf || lies.joint == kRightCalf;
				CHECK(std::hypot(at.x - first.x, at.y - first.y) < (knee && !own ? 2.5f : 0.05f));
			}
		}
	}
	// The old way to ask it: the left hand lies from the round's start and the right one from its middle.
	for (const auto& [hand, from] : { std::pair{ kLeftHand, 0.02f }, std::pair{ kRightHand, 0.52f } }) {
		const float made = 0.4f * STRIDE;
		const float back = Laid(from)[hand].place.y - Laid(from + 0.4f)[hand].place.y;
		CHECK(std::fabs(back - made) < 0.05f);
	}
}

TEST("crawl pose: all of it shown, no skin around a joint is in the ground, nor the toes, nor fingers held straight")
{
	for (const auto& body : { Body(), Body(1.1f, 0.92f, 1.05f), Body(0.93f, 1.08f, 0.95f) }) {
		for (int i = 0; i < 200; ++i) {
			auto laid = body;
			REQUIRE(Lay(laid, static_cast<float>(i) / 200.0f, 1.0f));
			const auto at = InActor(laid);
			for (const float toes : { 0.0f, 0.45f, 0.7f }) {  // standing, they are bent some 25 degrees
				CHECK(Limbs(at, 0.0f, toes) > -0.05f);
			}
			// Fingers are the game's to hold. Bent 30 degrees at each joint, or shut to a fist, their ends are in it by less than a unit.
			CHECK(Limbs(at, 0.52f, 0.45f) > -0.9f);
			CHECK(Limbs(at, 1.22f, 0.45f) > -0.9f);
			// ... and nothing hangs in the air: one knee and one hand carry.
			CHECK(std::min(at[kLeftCalf].place.z, at[kRightCalf].place.z) - KNEECAP < 0.05f);
			CHECK(std::min(at[kLeftHand].place.z, at[kRightHand].place.z) - PALM < 1.2f);
			CHECK(at[kHead].place.z > 30.0f);
		}
	}
}

TEST("crawl clip: no part turns the far way round from one key to the next, nor where the round closes")
{
	for (std::size_t key = 0; key < CrawlClip::KEYS; ++key) {
		const auto& a = CrawlClip::TABLE[key];
		const auto& b = CrawlClip::TABLE[(key + 1) % CrawlClip::KEYS];
		for (std::size_t part = 0; part < CrawlClip::PARTS; ++part) {
			float dot = 0.0f;
			float length = 0.0f;
			for (std::size_t i = 3 + part * 4; i < 7 + part * 4; ++i) {
				dot += a[i] * 1e-4f * b[i] * 1e-4f;
				length += a[i] * 1e-4f * a[i] * 1e-4f;
			}
			CHECK(std::fabs(length - 1.0f) < 1e-3f);
			CHECK(dot > 0.97f);  // under 30 degrees, and the same sign
		}
		for (std::size_t i = 0; i < 3; ++i) {
			CHECK(std::abs(a[i] - b[i]) < 100);  // the hips, by less than a hundredth of a leg
		}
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

TEST("crawl motion: the fall into the downed pose, which carries the body, is no crawl")
{
	Motion motion;
	Fall   fall;
	float  y = 0.0f;
	const auto go = [&](float a_speed, float a_seconds, bool a_down = true) {
		float most = 0.0f;
		for (float t = 0.0f; t < a_seconds; t += FRAME) {
			y += a_speed * FRAME;
			motion.Step({ .may = fall.Over(a_down, FRAME) && a_down, .y = y, .at = Later(FRAME) }, FRAME);
			most = std::max(most, motion.Weight());
		}
		return most;
	};
	CHECK(go(10.0f, 3.2f) == 0.0f);  // the fall
	CHECK(go(0.0f, 1.0f) == 0.0f);   // ... and lying still after it
	CHECK(go(DownRules::CRAWL_SPEED, 1.0f) == 1.0f);
	go(0.0f, 1.0f, false);           // helped up
	CHECK(go(10.0f, 3.2f) == 0.0f);  // down again: its fall counts from its start
	CHECK(go(DownRules::CRAWL_SPEED, 1.5f) == 1.0f);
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
	for (const auto& sits : { Sitting(), Slumped() }) {
		for (float phase = 0.0f; phase < 1.0f; phase += 0.125f) {
			auto before = InActor(sits);
			for (int i = 1; i <= 50; ++i) {
				auto laid = sits;
				REQUIRE(Lay(laid, phase, static_cast<float>(i) / 50.0f));
				const auto now = InActor(laid);
				CHECK(now[kPelvis].place.z < 45.0f);  // standing, it is at 69
				CHECK(now[kHead].place.z < 90.0f);    // ... and this at 121; on the knees it is about here
				// The hands of the first, held straight up over the head, have the longest way: down to the ground.
				for (std::size_t bone = 0; bone < kBones; ++bone) {
					CHECK(ArmReach::Length(now[bone].place - before[bone].place) < 10.0f);
				}
				// Each leg on its own side, all the way.
				CHECK(now[kLeftCalf].place.x < now[kRightCalf].place.x - 10.0f);
				CHECK(now[kLeftFoot].place.x < now[kRightFoot].place.x - 10.0f);
				before = now;
			}
		}
	}
}

TEST("crawl pose: on the way over from sitting, no limb goes into the ground further than the pose they sat in had it")
{
	for (const auto& sits : { Sitting(), Slumped() }) {
		const auto  from = InActor(sits);
		const float was = std::min(0.0f, Limbs(from, 0.52f, 0.45f));
		for (float phase = 0.0f; phase < 1.0f; phase += 0.0625f) {
			for (int i = 1; i <= 100; ++i) {
				auto laid = sits;
				REQUIRE(Lay(laid, phase, static_cast<float>(i) / 100.0f));
				const auto now = InActor(laid);
				CHECK(Limbs(now, 0.0f, 0.45f) > was - 0.5f);
				CHECK(Limbs(now, 0.52f, 0.45f) > was - 1.0f);  // bent fingers, as in the crawl itself
				// ... nor any joint at all, but where it sat lower.
				for (std::size_t bone = 0; bone < kBones; ++bone) {
					CHECK(now[bone].place.z > std::min(from[bone].place.z, 0.0f) - 0.01f);
				}
			}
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
