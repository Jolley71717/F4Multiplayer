#include "Test.h"

#include "game/TogetherPose.h"

#include <array>
#include <cmath>
#include <numbers>

// Where two friends stand and where their hands go (src/game/TogetherPose.h).

using namespace TogetherPose;

namespace
{
	bool Close(float a, float b, float a_by = 0.05f) { return std::abs(a - b) <= a_by; }
	bool Close(const Vec& a, const Vec& b, float a_by = 0.05f) { return Close(a.x, b.x, a_by) && Close(a.y, b.y, a_by) && Close(a.z, b.z, a_by); }
}

TEST("together pose: both games put the two in the same places, whoever asks")
{
	const Vec sam{ 1000, 2000, 50 };
	for (int i = 0; i < 24; ++i) {
		const float turn = static_cast<float>(i) * std::numbers::pi_v<float> / 12.0f;
		const auto  alex = From(sam, turn, 0.0f, 120.0f, 0.0f);
		for (const auto kind : { TogetherKind::kHug, TogetherKind::kHighFive }) {
			const auto here = Meet(kind, 1, sam, 2, alex);
			const auto there = Meet(kind, 2, alex, 1, sam);
			REQUIRE(here && there);
			CHECK(Close(here->us, there->them) && Close(here->them, there->us));
			CHECK(Close(Wrapped(here->ourHeading - there->theirHeading), 0.0f) && Close(Wrapped(here->theirHeading - there->ourHeading), 0.0f));
			// In the middle, and nobody past the other.
			CHECK(Close((here->us + here->them) * 0.5f, (sam + alex) * 0.5f));
			const auto before = alex - sam;
			const auto after = here->them - here->us;
			CHECK(before.x * after.x + before.y * after.y > 0.99f * Flat(before) * Flat(after));
		}
	}
}

TEST("together pose: a hug stands as the game's own two files fit")
{
	// Facing north, NPC1 is 39 units east and 5 south of NPC2 (docs/DESIGN.md).
	const auto meeting = Meet(TogetherKind::kHug, 1, {}, 2, { HUG_RIGHT, HUG_AHEAD, 0 });
	REQUIRE(meeting);
	CHECK(Close(Wrapped(meeting->ourHeading), 0.0f) && Close(Wrapped(meeting->theirHeading), 0.0f));
	CHECK(Close(meeting->them - meeting->us, { 39, -5, 0 }));
	CHECK(HugOf(1, 2) == Pose::kHugLeft);
	CHECK(HugOf(2, 1) == Pose::kHugRight);
	// On each other's very spot, or somewhere that is no number.
	CHECK(Meet(TogetherKind::kHug, 1, {}, 2, {}));
	CHECK(!Meet(TogetherKind::kHug, 1, {}, 2, { NAN, 0, 0 }));
	CHECK(!Meet(TogetherKind::kHands, 1, {}, 2, { 50, 0, 0 }));
}

TEST("together pose: a high five's hands meet in one place, within an arm's reach")
{
	const auto meeting = Meet(TogetherKind::kHighFive, 4, { 10, 0, 0 }, 9, { -60, 90, 0 });
	REQUIRE(meeting);
	const float met = (FIVE_CLAP + FIVE_HELD) * 0.5f;
	const auto  ours = HighFive(meeting->us, meeting->ourHeading, met);
	const auto  theirs = HighFive(meeting->them, meeting->theirHeading, met);
	REQUIRE(ours && theirs);
	CHECK(Close(ours->at, theirs->at) && ours->weight == 1.0f && theirs->weight == 1.0f);
	// A human's shoulder is about 17 to the side and 100 up, their arm 37 long.
	const auto way = ours->at - From(meeting->us, meeting->ourHeading, 17.0f, 0.0f, 100.0f);
	CHECK(std::hypot(way.x, way.y, way.z) < 37.0f);
	// The hand never jumps, and ends where the animation has it.
	auto last = HighFive({}, 0.0f, 0.0f);
	REQUIRE(last);
	CHECK(last->weight == 0.0f);
	for (float t = 0.005f; t < FIVE_DONE; t += 0.005f) {
		const auto now = HighFive({}, 0.0f, t);
		REQUIRE(now);
		CHECK(Close(now->at, last->at, 3.0f) && Close(now->weight, last->weight, 0.05f));
		last = now;
	}
	CHECK(last->weight < 0.01f);
	CHECK(!HighFive({}, 0.0f, FIVE_DONE));
	CHECK(!HighFive({}, 0.0f, -1.0f));
}

TEST("together pose: hand in hand it is the hand on the friend's side, and it doesn't flicker")
{
	const Vec us{ 5, 5, 0 };
	CHECK(RightOf(us, 0.0f, { 45, 5, 0 }) > 39.0f);
	CHECK(RightOf(us, std::numbers::pi_v<float>, { 45, 5, 0 }) < -39.0f);
	CHECK(HandOn(30.0f, Pose::kNone) == Pose::kHandRight);
	CHECK(HandOn(-30.0f, Pose::kNone) == Pose::kHandLeft);
	CHECK(HandOn(-10.0f, Pose::kHandRight) == Pose::kHandRight);
	CHECK(HandOn(-30.0f, Pose::kHandRight) == Pose::kHandLeft);
	CHECK(HandOn(0.0f, Pose::kNone) == Pose::kHandRight);
	const auto hand = Held({ 0, 0, 0 }, { 60, 0, 10 }, 5.0f);
	CHECK(Close(hand.at, { 30, 0, 5 + HANDS_UP }) && hand.weight == 1.0f);
	CHECK(Held({}, {}, 0.0f).weight == 0.0f);
}

TEST("together pose: the way to each other begins where they stood and turns the short way round")
{
	CHECK(Close(Between({ 1, 2, 3 }, { 9, 9, 9 }, 0.0f), { 1, 2, 3 }));
	CHECK(Close(Between({ 1, 2, 3 }, { 9, 9, 9 }, 60.0f), { 9, 9, 9 }));
	CHECK(Close(Turned(3.0f, -3.0f, 60.0f), -3.0f));
	const float half = Turned(3.0f, -3.0f, STEP_LASTS * 0.5f);
	CHECK(std::abs(half) > 3.0f);  // over the south, not over the north
}

TEST("together pose: the friend meant is the one beside us in the middle of the view")
{
	const Vec                 eye{ 0, 0, 120 };
	const Vec                 north{ 0, 1, 0 };
	const std::array          friends{ Near{ 7, { 60, 100, 0 } }, Near{ 8, { 5, 110, 0 } }, Near{ 9, { 0, -60, 0 } } };
	const std::array          far{ Near{ 7, { 0, 400, 0 } } };
	const std::array          upstairs{ Near{ 7, { 0, 80, 120 } } };
	CHECK(FriendLookedAt({}, eye, north, friends) == 8u);
	CHECK(FriendLookedAt({}, eye, { 0, -1, 0 }, friends) == 9u);
	CHECK(FriendLookedAt({}, eye, { -1, 0, 0 }, friends) == 0u);
	CHECK(FriendLookedAt({}, eye, north, far) == 0u);
	CHECK(FriendLookedAt({}, eye, north, upstairs) == 0u);
	CHECK(FriendLookedAt({}, eye, north, {}) == 0u);
}

TEST("together pose: whatever happens to our player ends a hug, and walking doesn't end holding hands")
{
	CHECK(!Ends(TogetherKind::kHug, {}));
	CHECK(!Ends(TogetherKind::kHands, {}));
	for (const auto any : { &Facts::down, &Facts::fighting, &Facts::powerArmor, &Facts::drawn, &Facts::hurt, &Facts::menu, &Facts::tumbling, &Facts::friendGone }) {
		Facts facts;
		facts.*any = true;
		for (const auto kind : { TogetherKind::kHug, TogetherKind::kHighFive, TogetherKind::kHands }) {
			CHECK(Ends(kind, facts));
		}
	}
	for (const auto standing : { &Facts::walks, &Facts::sneaks, &Facts::seated, &Facts::inAir, &Facts::scene }) {
		Facts facts;
		facts.*standing = true;
		CHECK(Ends(TogetherKind::kHug, facts) && Ends(TogetherKind::kHighFive, facts));
		CHECK(!Ends(TogetherKind::kHands, facts));
	}
	CHECK(Ends(TogetherKind::kHands, { .there = false }));
}

TEST("together pose: each pose has an action of its own")
{
	for (const auto pose : { Pose::kNone, Pose::kHugRight, Pose::kHugLeft, Pose::kHighFive, Pose::kHandLeft, Pose::kHandRight }) {
		CHECK(PoseOf(ActionOf(pose)) == pose);
		CHECK(ActionOf(pose) <= Protocol::ShotAction::kMax);
	}
	CHECK(!PoseOf(Protocol::ShotAction::kClap));
	CHECK(!PoseOf(Protocol::ShotAction::kDrinkStop));
}

TEST("together pose: a hug's file that comes in late is looked for during two seconds, and not after a new hug began")
{
	StopAgain stop;
	CHECK(!stop.Waiting() && !stop.Due(100.0f));
	stop.Begin(10.0f);
	int looks = 0;
	for (int i = 0; i <= 300; ++i) {
		looks += stop.Due(10.0f + static_cast<float>(i) * 0.01f);
	}
	CHECK(looks == StopAgain::TIMES);
	CHECK(!stop.Waiting());
	stop.Begin(20.0f);
	CHECK(!stop.Due(20.1f));
	stop.Cancel();
	CHECK(!stop.Due(30.0f));
}
