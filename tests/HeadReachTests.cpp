#include "Test.h"

#include "game/HeadReach.h"

#include <array>
#include <cmath>
#include <limits>
#include <random>
#include <set>
#include <string>

// Two friends' heads brought together over a hug (src/game/HeadReach.h).

using namespace HeadReach;

namespace
{
	using Spine = std::array<Bone, BONES>;

	Turn About(Vec a_axis, float a_degrees) { return Turned({}, a_axis * (Radians(a_degrees) / Length(a_axis))); }
	bool Close(const Vec& a, const Vec& b, float a_by = 0.05f) { return Length(a - b) < a_by; }
	bool IsTurn(const Turn& a)
	{
		for (int i = 0; i < 3; ++i) {
			if (std::abs(Length(a.row[i]) - 1.0f) > 1e-3f || std::abs(Dot(a.row[i], a.row[(i + 1) % 3])) > 1e-3f) {
				return false;
			}
		}
		return Dot(Cross(a.row[0], a.row[1]), a.row[2]) > 0.99f;
	}

	// About a grown human in the game's units, facing +y turned by a_heading (0 along +y, a quarter turn along +x): the bone the
	// spine stands on, and the spine up to the head, which looks a_aside degrees to the body's left.
	struct Body
	{
		Bone  below;
		Spine spine;
	};
	Body Standing(const Vec& a_feet, float a_heading, float a_aside = 0.0f)
	{
		Body out;
		out.below = { Turned(Looking({ 0, 1, 0 }, { 0, 0, 1 }), Vec{ 0, 0, -Radians(a_heading) }), a_feet + Vec{ 0, 0, 68 } };
		out.spine = { { { About({ 0, 0, 1 }, 6), { 4, 0, 0 } }, { About({ 0, 0, 1 }, -9), { 9, 0, 0 } }, { {}, { 10, 0, 0 } }, { About({ 0, 0, 1 }, 22), { 22, -4, 0 } }, { About({ 0, 0, 1 }, -19), { 8, 0, 0 } } } };
		out.spine[NECK].turn = Turned(out.spine[NECK].turn, { Radians(a_aside * 0.5f), 0, 0 });
		out.spine[HEAD].turn = Turned(out.spine[HEAD].turn, { Radians(a_aside * 0.5f), 0, 0 });
		return out;
	}
	Bone HeadOf(const Body& a_body)
	{
		auto at = a_body.below;
		for (const auto& bone : a_body.spine) {
			at = Under(at, bone);
		}
		return at;
	}
	// The hug: hip to hip about 20 apart, breast to breast, each looking past the other.
	const Body ONE = Standing({ 500, -300, 20 }, 90, 65);
	const Body OTHER = Standing({ 520, -302, 20 }, -90, -65);

	float Degrees(const Turn& a_from, const Turn& a_to) { return Length(Between(a_from, a_to)) * 57.29578f; }
}

TEST("head reach: a standing body's head looks where the body does, crown up")
{
	const auto head = HeadOf(Standing({}, 0));
	CHECK(Dot(AheadOf(head.turn), { 0, 1, 0 }) > 0.999f);
	CHECK(Dot(UpOf(head.turn), { 0, 0, 1 }) > 0.999f);
	CHECK(Close(head.turn.row[2], { -1, 0, 0 }, 0.02f));  // the third axis is its left
	CHECK(head.place.z > 115.0f && head.place.z < 125.0f);
	const auto east = HeadOf(Standing({}, 90));
	CHECK(Dot(AheadOf(east.turn), { 1, 0, 0 }) > 0.999f);
}

TEST("head reach: what lies between two turns leads from the one to the other, half a turn too")
{
	std::mt19937                          rng{ 5 };
	std::uniform_real_distribution<float> any{ -1.0f, 1.0f };
	for (int i = 0; i < 2000; ++i) {
		const auto from = About({ any(rng), any(rng), any(rng) + 2.0f }, any(rng) * 180.0f);
		const auto by = Vec{ any(rng), any(rng), any(rng) };
		const auto to = Turned(from, by * (i % 4 == 0 ? std::numbers::pi_v<float> / Length(by) : i % 4 == 1 ? 0.001f : 1.7f));
		const auto way = Between(from, to);
		CHECK(Length(way) < 3.1417f);
		const auto there = Turned(from, way);
		for (int row = 0; row < 3; ++row) {
			CHECK(Close(there.row[row], to.row[row], 0.005f));
		}
	}
}

TEST("head reach: two mouths meet in one place, face to face, whoever is asked first")
{
	Settings settings;
	settings.gap = 0.0f;
	const auto     one = HeadOf(ONE);
	const auto     other = HeadOf(OTHER);
	const auto     here = Meet(one, other, settings);
	const auto     there = Meet(other, one, settings);
	REQUIRE(here && there);
	CHECK(Close(here->one.mouth, here->other.mouth, 1e-3f));  // no gap
	CHECK(Close(here->one.mouth, there->other.mouth, 1e-3f) && Close(here->other.mouth, there->one.mouth, 1e-3f));
	for (int row = 0; row < 3; ++row) {
		CHECK(Close(here->one.head.row[row], there->other.head.row[row], 1e-3f));
	}
	CHECK(IsTurn(here->one.head) && IsTurn(here->other.head));
	CHECK(Dot(AheadOf(here->one.head), AheadOf(here->other.head)) < -0.9999f);
	CHECK(std::abs(AheadOf(here->one.head).z) < 1e-4f);
	// Between the two, at the height of a mouth.
	CHECK(Length(here->one.mouth - (one.place + other.place) * 0.5f) < 2.0f);
	CHECK(here->one.mouth.z < one.place.z);

	auto apart = settings;
	apart.gap = 3.0f;
	const auto wide = Meet(one, other, apart);
	REQUIRE(wide);
	CHECK(std::abs(Length(wide->one.mouth - wide->other.mouth) - 3.0f) < 1e-3f);
	CHECK(Length(wide->one.mouth - one.place) < Length(wide->other.mouth - one.place));  // each on its own side
	// As built the lips press together a little: each a bit past the middle, never by the 1.2 that cut into the faces.
	const auto built = Meet(one, other, {});
	REQUIRE(built);
	const float into = Dot(built->one.mouth - built->other.mouth, AheadOf(built->one.head));
	CHECK(into > 0.3f && into < 1.0f);
	CHECK(Close((built->one.mouth + built->other.mouth) * 0.5f, here->one.mouth, 1e-3f));
}

TEST("head reach: each head leans to its own right, so the noses pass each other")
{
	const Settings settings;
	const auto     meeting = Meet(HeadOf(ONE), HeadOf(OTHER), settings);
	REQUIRE(meeting);
	const auto crossed = Degrees(Looking(AheadOf(meeting->one.head), UpOf(meeting->one.head)), Looking(AheadOf(meeting->one.head), UpOf(meeting->other.head)));
	CHECK(std::abs(crossed - 2.0f * settings.tilt) < 0.1f);
	const auto right = meeting->one.head.row[2] * -1.0f;
	CHECK(Dot(right, { 0, 0, -1 }) > 0.4f);  // its right side is the lower one
	// A nose's tip is about 2.2 above the lips and 1.2 ahead of them: side by side they need about 2.
	const auto tip = [](const Goal& a_goal) { return a_goal.mouth + UpOf(a_goal.head) * 2.2f + AheadOf(a_goal.head) * 1.2f; };
	const auto between = tip(meeting->one) - tip(meeting->other);
	const auto across = between - AheadOf(meeting->one.head) * Dot(between, AheadOf(meeting->one.head));
	CHECK(Length(across) > 2.0f);
}

TEST("head reach: out of the hug both mouths come to the place and both heads look at each other")
{
	const Settings settings;
	const auto     meeting = Meet(HeadOf(ONE), HeadOf(OTHER), settings);
	REQUIRE(meeting);
	for (const auto& [body, goal] : { std::pair{ ONE, meeting->one }, std::pair{ OTHER, meeting->other } }) {
		auto       now = body;
		const auto posed = Pose(now.below, now.spine, goal, settings, 1.0f);
		REQUIRE(posed);
		const auto head = HeadOf(now);
		CHECK(posed->off < 0.05f);
		CHECK(Close(MouthOf(head, settings.mouth), goal.mouth));
		CHECK(Close(posed->mouth, goal.mouth));
		CHECK(Close(posed->animated.place, HeadOf(body).place, 1e-3f));
		CHECK(Dot(AheadOf(head.turn), AheadOf(goal.head)) > 0.98f);
		for (std::size_t i = 0; i < BONES; ++i) {
			CHECK(IsTurn(now.spine[i].turn));
			CHECK(Close(now.spine[i].place, body.spine[i].place, 1e-6f));  // turned, never pulled out
			CHECK(Degrees(body.spine[i].turn, now.spine[i].turn) <= settings.limits[i] + 0.1f);
		}
		CHECK(Degrees(body.spine[NECK].turn, now.spine[NECK].turn) > 10.0f);  // the neck takes its share
	}
}

TEST("head reach: any place, near or far, keeps every bone within its limit and whole")
{
	std::mt19937                          rng{ 11 };
	std::uniform_real_distribution<float> any{ -1.0f, 1.0f };
	const Settings                        settings;
	const auto                            mouth = MouthOf(HeadOf(ONE), settings.mouth);
	for (int i = 0; i < 3000; ++i) {
		const Vec way{ any(rng), any(rng), any(rng) };
		if (Length(way) < 0.1f) {
			continue;
		}
		const float far = i % 3 == 0 ? 2.0f : i % 3 == 1 ? 30.0f : 5000.0f;
		const Goal  goal{ mouth + way * (far / Length(way)), About({ any(rng), any(rng), 1.0f }, any(rng) * 180.0f) };
		auto        now = ONE;
		const auto  posed = Pose(now.below, now.spine, goal, settings, 1.0f);
		REQUIRE(posed);
		CHECK(Finite(posed->mouth) && Close(posed->mouth, MouthOf(HeadOf(now), settings.mouth), 0.01f));
		for (std::size_t bone = 0; bone < BONES; ++bone) {
			CHECK(IsTurn(now.spine[bone].turn));
			CHECK(Degrees(ONE.spine[bone].turn, now.spine[bone].turn) <= settings.limits[bone] + 0.1f);
		}
	}
	// Straight ahead of the face and out of reach: it leans there as far as it goes.
	const auto goal = Goal{ mouth + AheadOf(HeadOf(ONE).turn) * 60.0f, HeadOf(ONE).turn };
	auto       now = ONE;
	const auto posed = Pose(now.below, now.spine, goal, settings, 1.0f);
	REQUIRE(posed);
	CHECK(posed->off > 20.0f && posed->off < 55.0f);
	CHECK(std::abs(Length(goal.mouth - posed->mouth) - posed->off) < 0.05f);
}

TEST("head reach: it comes and goes softly from where the animation has the head")
{
	const Settings settings;
	const auto     meeting = Meet(HeadOf(ONE), HeadOf(OTHER), settings);
	REQUIRE(meeting);
	Vec last = MouthOf(HeadOf(ONE), settings.mouth);
	for (int i = 0; i <= 100; ++i) {
		auto       now = ONE;
		const auto posed = Pose(now.below, now.spine, meeting->one, settings, static_cast<float>(i) * 0.01f);
		REQUIRE(posed);
		CHECK(Length(posed->mouth - last) < (i == 0 ? 0.01f : 0.5f));
		last = posed->mouth;
	}
	CHECK(Close(last, meeting->one.mouth));
}

TEST("head reach: a hug that sways moves the heads as little as it does itself")
{
	const Settings settings;
	Vec            last{};
	for (int i = 0; i <= 200; ++i) {
		const float sway = std::sin(static_cast<float>(i) * 0.03f);
		auto        one = Standing({ 500, -300, 20 }, 90.0f + 4.0f * sway, 65.0f - 30.0f * sway);
		const auto  other = Standing({ 520.0f + sway, -302, 20 }, -90, -65.0f - 10.0f * sway);
		const auto  meeting = Meet(HeadOf(one), HeadOf(other), settings);
		REQUIRE(meeting);
		const auto posed = Pose(one.below, one.spine, meeting->one, settings, 1.0f);
		REQUIRE(posed);
		CHECK(posed->off < 0.1f);
		CHECK(i == 0 || Length(posed->mouth - last) < 0.5f);
		last = posed->mouth;
	}
}

TEST("head reach: what is no number, or no such spine, leaves the bones as they are")
{
	constexpr float NONE = std::numeric_limits<float>::quiet_NaN();
	constexpr float ENDLESS = std::numeric_limits<float>::infinity();
	const Settings  settings;
	const auto      head = HeadOf(ONE);
	for (const auto place : { Vec{ NONE, 0, 0 }, Vec{ 0, ENDLESS, 0 } }) {
		auto now = ONE;
		CHECK(!Pose(now.below, now.spine, { place, head.turn }, settings, 1.0f));
		CHECK(Close(HeadOf(now).place, head.place, 1e-6f));
		auto broken = head;
		broken.place = place;
		CHECK(!Meet(broken, HeadOf(OTHER), settings));
		CHECK(!Meet(HeadOf(OTHER), broken, settings));
	}
	auto now = ONE;
	now.below.place.x = NONE;
	const auto was = now.spine[NECK].turn;
	CHECK(!Pose(now.below, now.spine, { head.place, head.turn }, settings, 1.0f));
	CHECK(Close(now.spine[NECK].turn.row[0], was.row[0], 1e-6f));
	CHECK(!Pose(ONE.below, std::span{ now.spine }.first(4), { head.place, head.turn }, settings, 1.0f));
	CHECK(!Meet(head, { head.turn, head.place + Vec{ 0, 0, 10 } }, settings));  // the one over the other
	// Nothing may turn: nothing does.
	auto stiff = settings;
	stiff.limits = {};
	now = ONE;
	const auto posed = Pose(now.below, now.spine, { head.place + Vec{ 10, 0, 0 }, head.turn }, stiff, 1.0f);
	REQUIRE(posed);
	CHECK(Close(HeadOf(now).place, head.place, 1e-3f));
}

TEST("head reach: it eases in and out, and turned back halfway it goes on from there")
{
	Ease ease;
	CHECK(!ease.Any() && ease.Weight() == 0.0f);
	ease.Step(true, COMES * 0.5f);
	CHECK(std::abs(ease.Weight() - 0.5f) < 0.01f);
	ease.Step(false, 0.0f);
	CHECK(std::abs(ease.Weight() - 0.5f) < 0.01f);
	ease.Step(true, 10.0f);
	CHECK(ease.Weight() == 1.0f);
	ease.Step(false, GOES * 0.5f);
	CHECK(ease.Any() && ease.Weight() < 1.0f);
	ease.Step(false, GOES);
	CHECK(!ease.Any());
	ease.Step(true, std::numeric_limits<float>::quiet_NaN());
	CHECK(!ease.Any());
}

TEST("head reach: every number has a name of its own and begins within its bounds")
{
	Settings              settings;
	std::set<std::string> names;
	std::set<float*>      values;
	for (const auto& number : Numbers(settings)) {
		names.insert(number.name);
		values.insert(number.value);
		CHECK(*number.value >= number.least && *number.value <= number.most);
	}
	CHECK(names.size() == Numbers(settings).size() && values.size() == names.size());
}
