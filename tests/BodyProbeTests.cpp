#include "Test.h"

#include "game/BodyProbe.h"

#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

// The game-free half of the dev channel's `bodies` probes (src/game/BodyProbe.h): their arguments, the rigid move of a whole
// ragdoll, the reads of engine memory whose layout they find out, and the corpse watch's track.
namespace
{
	using BodyProbe::Vec3;

	constexpr float NaN = std::numeric_limits<float>::quiet_NaN();

	bool Near(float a_a, float a_b, float a_within = 1.0e-3f) { return std::fabs(a_a - a_b) <= a_within; }
	bool Near(const Vec3& a_a, const Vec3& a_b, float a_within = 1.0e-3f) { return Near(a_a[0], a_b[0], a_within) && Near(a_a[1], a_b[1], a_within) && Near(a_a[2], a_b[2], a_within); }

	std::uint32_t Word(float a_f)
	{
		std::uint32_t w = 0;
		std::memcpy(&w, &a_f, sizeof(w));
		return w;
	}

	std::vector<std::string_view> Args(std::string_view a_text) { return BodyProbe::Split(a_text); }
}

TEST("body probes: arguments are split on spaces, refs are hex and never 0, numbers finite and bounded")
{
	CHECK(Args("  move  0001A2B3 1 2   3 ").size() == 5);
	CHECK(Args("").empty());
	CHECK(BodyProbe::ParseRef("0001A2B3") == 0x0001A2B3u);
	CHECK(BodyProbe::ParseRef("ff00000a") == 0xFF00000Au);
	CHECK(!BodyProbe::ParseRef("0"));
	CHECK(!BodyProbe::ParseRef("123456789"));
	CHECK(!BodyProbe::ParseRef("12G4"));
	CHECK(!BodyProbe::ParseRef(""));
	CHECK(BodyProbe::ParseNumber("-12.5", 100.0f) == -12.5f);
	CHECK(!BodyProbe::ParseNumber("101", 100.0f));
	CHECK(!BodyProbe::ParseNumber("nan", 100.0f));
	CHECK(!BodyProbe::ParseNumber("inf", 1.0e30f));
	CHECK(!BodyProbe::ParseNumber("3x", 100.0f));
}

TEST("body probes: move takes a ref, three offsets within 512, a mode a|b|c and a yaw within 180")
{
	std::string error;
	auto        args = Args("0001A2B3 300 -20 4");
	auto        move = BodyProbe::ParseMove(args, error);
	REQUIRE(move.has_value());
	CHECK(error.empty());
	CHECK(move->ref == 0x0001A2B3u);
	CHECK(Near(move->delta, { 300.0f, -20.0f, 4.0f }));
	CHECK(move->mode == BodyProbe::MoveMode::kBodies);
	CHECK(move->yawDegrees == 0.0f);

	args = Args("0001A2B3 0 0 10 c");
	move = BodyProbe::ParseMove(args, error);
	REQUIRE(move.has_value());
	CHECK(move->mode == BodyProbe::MoveMode::kRagdollData);
	args = Args("0001A2B3 0 0 10 a 90");
	move = BodyProbe::ParseMove(args, error);
	REQUIRE(move.has_value());
	CHECK(move->yawDegrees == 90.0f);

	for (const auto bad : { "0001A2B3 600 0 0", "0001A2B3 0 0", "0001A2B3 0 0 0 d", "0001A2B3 0 0 0 a 181", "0 1 1 1", "0001A2B3 nan 0 0", "0001A2B3 1 2 3 a 4 5" }) {
		args = Args(bad);
		CHECK(!BodyProbe::ParseMove(args, error));
		CHECK(!error.empty());
	}
}

TEST("body probes: drive takes a ref, a bone, a velocity within 1500 or a point, and 1-300 frames")
{
	std::string error;
	auto        args = Args("0001A2B3 Spine2 vel 0 200 0 30");
	auto        drive = BodyProbe::ParseDrive(args, error);
	REQUIRE(drive.has_value());
	CHECK(drive->bone == "Spine2");
	CHECK(!drive->toPoint);
	CHECK(Near(drive->value, { 0.0f, 200.0f, 0.0f }));
	CHECK(drive->frames == 30);

	args = Args("0001A2B3 - to -80000.5 90000 7000");
	drive = BodyProbe::ParseDrive(args, error);
	REQUIRE(drive.has_value());
	CHECK(drive->toPoint);
	CHECK(drive->frames == 60);
	CHECK(Near(drive->value, { -80000.5f, 90000.0f, 7000.0f }, 0.1f));

	for (const auto bad : { "0001A2B3 Spine2 vel 1200 1200 0", "0001A2B3 Spine2 fly 0 0 0", "0001A2B3 Spine2 vel 0 0 0 0", "0001A2B3 Spine2 vel 0 0 0 301", "0001A2B3 Spine2 vel 0 0 0 2.5",
			 "0001A2B3 Spine2 vel 0 0" }) {
		args = Args(bad);
		CHECK(!BodyProbe::ParseDrive(args, error));
	}
}

TEST("body probes: a bone is steered towards a point in a tenth of a second, at most 600 units a second")
{
	CHECK(Near(BodyProbe::SteerVelocity({ 0, 0, 0 }, { 10, 0, 0 }), { 100.0f, 0.0f, 0.0f }));
	const auto far = BodyProbe::SteerVelocity({ 0, 0, 0 }, { 0, 1000, 0 });
	CHECK(Near(BodyProbe::Length(far), 600.0f));
	CHECK(Near(far, { 0.0f, 600.0f, 0.0f }));
	CHECK(Near(BodyProbe::SteerVelocity({ 5, 5, 5 }, { 5, 5, 5 }), { 0, 0, 0 }));
	CHECK(Near(BodyProbe::SteerVelocity({ NaN, 0, 0 }, { 1, 0, 0 }), { 0, 0, 0 }));
}

TEST("body probes: a rigid move keeps every bone where it was against the others")
{
	const Vec3          pivot{ 100, 100, 0 };
	BodyProbe::BodyPose a{ BodyProbe::YawMatrix(0.3f), { 110, 100, 5 } };
	BodyProbe::BodyPose b{ BodyProbe::YawMatrix(-1.0f), { 100, 130, 20 } };
	const float         yaw = std::numbers::pi_v<float> / 2.0f;
	const Vec3          delta{ 300, 0, 4 };
	const auto          a2 = BodyProbe::RigidMove(a, pivot, yaw, delta);
	const auto          b2 = BodyProbe::RigidMove(b, pivot, yaw, delta);
	// a quarter turn about the pivot, then the delta
	CHECK(Near(a2.position, { 400.0f, 110.0f, 9.0f }));
	CHECK(Near(b2.position, { 370.0f, 100.0f, 24.0f }));
	// the distance between two bones, and their relative turn, are the same
	CHECK(Near(BodyProbe::Length(BodyProbe::Sub(a.position, b.position)), BodyProbe::Length(BodyProbe::Sub(a2.position, b2.position))));
	CHECK(Near(a2.rotation.cols[0], BodyProbe::YawMatrix(0.3f + yaw).cols[0]));
	CHECK(Near(b2.rotation.cols[1], BodyProbe::YawMatrix(-1.0f + yaw).cols[1]));
	CHECK(Near(a2.rotation.cols[2], { 0, 0, 1 }));
	// no turn: a translation alone
	const auto a3 = BodyProbe::RigidMove(a, pivot, 0.0f, delta);
	CHECK(Near(a3.position, { 410.0f, 100.0f, 9.0f }));
	CHECK(Near(a3.rotation.cols[0], a.rotation.cols[0]));
	CHECK(!BodyProbe::Finite(BodyProbe::RigidMove(a, pivot, NaN, delta)));
}

TEST("body probes: the units of the engine's transform read are told by its translation against the body's")
{
	constexpr float scale = 69.99125f;
	const Vec3      body{ -1130.0f, 1280.0f, 3.5f };
	CHECK(BodyProbe::UnitsOf(body, body, scale) == BodyProbe::Units::kHavok);
	CHECK(BodyProbe::UnitsOf(BodyProbe::Scale(body, scale), body, scale) == BodyProbe::Units::kGame);
	CHECK(BodyProbe::UnitsOf({ 0.0f, 0.0f, 0.0f }, body, scale) == BodyProbe::Units::kUnknown);
	CHECK(BodyProbe::UnitsOf({ NaN, 0.0f, 0.0f }, body, scale) == BodyProbe::Units::kUnknown);
	CHECK(BodyProbe::UnitsOf({ 0.001f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, scale) == BodyProbe::Units::kHavok);
}

TEST("body probes: body ids are found in a mouse spring's words, never 0 or the invalid id")
{
	const std::array<std::uint32_t, 8> words{ 0x12345678, 0, 0xFFFF0001, 0, 0, 0, 417, 0x7FFFFFFF };
	const std::array<std::uint32_t, 4> ids{ 400, 417, 0x7FFFFFFF, 0 };
	const auto                         hits = BodyProbe::FindIds(words, ids);
	REQUIRE(hits.size() == 1);
	CHECK(hits[0].offset == 0x18);
	CHECK(hits[0].index == 1);
	CHECK(BodyProbe::SPRING_BODY_OFFSET == 0x18);
}

TEST("body probes: points near the player are found in 16-byte vectors, in game units")
{
	constexpr float scale = 69.99125f;
	const Vec3      eye{ -79000.0f, 90000.0f, 7200.0f };
	std::array<std::uint32_t, 12> words{};
	// +0x10: a point 100 units ahead of the eye, in Havok units; +0x20: far away
	const Vec3 ahead = BodyProbe::Scale(Vec3{ -78900.0f, 90000.0f, 7200.0f }, 1.0f / scale);
	words[4] = Word(ahead[0]);
	words[5] = Word(ahead[1]);
	words[6] = Word(ahead[2]);
	words[8] = Word(1.0f);
	words[9] = Word(2.0f);
	words[10] = Word(3.0f);
	const auto points = BodyProbe::FindPoints(words, eye, scale, 600.0f);
	REQUIRE(points.size() == 1);
	CHECK(points[0].offset == 0x10);
	CHECK(Near(points[0].point, { -78900.0f, 90000.0f, 7200.0f }, 0.5f));
}

TEST("body probes: a velocity set is found in a motion's words, a zero one never")
{
	std::array<std::uint32_t, 32> words{};
	const Vec3                    v{ 0.0f, 2.857f, 0.0f };
	words[16] = Word(v[0]);
	words[17] = Word(v[1]);
	words[18] = Word(v[2]);
	const auto at = BodyProbe::FindVector(words, v, 1.0e-3f);
	REQUIRE(!at.empty());
	CHECK(at.front() == 0x40);
	CHECK(BodyProbe::FindVector(words, { 0, 0, 0 }, 1.0e-3f).empty());
	CHECK(BodyProbe::FindVector(words, { 1, 1, 1 }, 1.0e-3f).empty());
}

TEST("body probes: words are dumped with their offsets; motion bits, bone hashes and names read as the engine's")
{
	const std::array<std::uint32_t, 2> words{ 0xDEADBEEF, 1 };
	CHECK(BodyProbe::HexWords(words) == "+00:DEADBEEF +04:00000001");
	CHECK(BodyProbe::MotionKind(0x2 | 0x8) == "dynamic");
	CHECK(BodyProbe::Active(0x2 | 0x8));
	CHECK(!BodyProbe::Active(0x2));
	CHECK(BodyProbe::MotionKind(0x4) == "keyframed");
	CHECK(BodyProbe::MotionKind(0x1) == "static");
	CHECK(BodyProbe::MotionKind(0) == "none");
	static_assert(BodyProbe::BoneHash("") == 0x811C9DC5u);
	static_assert(BodyProbe::BoneHash("a") == 0xE40C292Cu);
	CHECK(BodyProbe::BoneHash("Bip01 Spine2") != BodyProbe::BoneHash("Bip01 Spine1"));
	CHECK(BodyProbe::BoneMatches("Bip01 Spine2", "Spine2"));
	CHECK(BodyProbe::BoneMatches("SPINE2", "Spine2"));
	CHECK(BodyProbe::BoneMatches("anything", "-"));
	CHECK(!BodyProbe::BoneMatches("Bip01 Head", "Spine"));
	CHECK(!BodyProbe::BoneMatches("Bip01 Head", ""));
}

TEST("body probes: the engine's let-go is called only where the game has 1.11.240's bytes")
{
	const std::array<std::uint8_t, 13> game{ 0x83, 0xB9, 0xE8, 0x0C, 0x00, 0x00, 0x00, 0x0F, 0x85, 0xE3, 0x27, 0x00, 0x00 };
	CHECK(BodyProbe::EndIfHeldMatches(game));
	auto other = game;
	other[2] = 0xE0;  // another offset of grabType
	CHECK(!BodyProbe::EndIfHeldMatches(other));
	CHECK(!BodyProbe::EndIfHeldMatches(std::span{ game }.first(4)));
	// Its jump lands on the grab's end: +D6A700 + 13 + 0x27E3 = +D6CEF0 (2233050 in 1.11.240).
	CHECK(BodyProbe::EndIfHeldTarget(game, 0xD6A700) == std::uintptr_t{ 0xD6CEF0 });
	CHECK(!BodyProbe::EndIfHeldTarget(other, 0xD6A700));
	CHECK(!BodyProbe::EndIfHeldTarget(std::span{ game }.first(9), 0xD6A700));
	auto back = game;
	back[9] = 0xF0;
	back[10] = 0xFF;
	back[11] = 0xFF;
	back[12] = 0xFF;  // a jump 16 bytes back
	CHECK(BodyProbe::EndIfHeldTarget(back, 0x1000) == std::uintptr_t{ 0x1000 + 13 - 16 });
}

TEST("body probes: a body set by mode a is checked where it landed, in Havok units")
{
	using BodyProbe::Units;
	const float hk = 1.0f / 70.0f;
	// Read and written in game units: the body (Havok units) lands at a 70th of it.
	CHECK(BodyProbe::PlacedAsMeant({ 10.0f, 20.0f, 1.0f }, { 700.0f, 1400.0f, 70.0f }, Units::kGame, hk));
	// The engine took game units as Havok's: the body 70 times as far.
	CHECK(!BodyProbe::PlacedAsMeant({ 700.0f, 1400.0f, 70.0f }, { 700.0f, 1400.0f, 70.0f }, Units::kGame, hk));
	CHECK(BodyProbe::PlacedAsMeant({ 10.0f, 20.0f, 1.0f }, { 10.0f, 20.0f, 1.0f }, Units::kHavok, hk));
	CHECK(!BodyProbe::PlacedAsMeant({ 10.0f, 20.0f, 1.0f }, { 10.0f, 20.0f, 1.0f }, Units::kUnknown, hk));
	CHECK(!BodyProbe::PlacedAsMeant({ NaN, 20.0f, 1.0f }, { 10.0f, 20.0f, 1.0f }, Units::kHavok, hk));
	CHECK(!BodyProbe::PlacedAsMeant({ 9.0f, 20.0f, 1.0f }, { 10.0f, 20.0f, 1.0f }, Units::kHavok, hk));  // not moved: a unit off
}

TEST("body probes: a watched corpse's track says how far and how fast it went, and when it started moving")
{
	BodyProbe::Track t;
	CHECK(!t.Seen());
	t.Sample({ 0, 0, 0 }, 0.0f, 0.0f);
	t.Sample({ 1, 0, 0 }, 0.016f, 0.1f);  // a twitch: not moved yet
	CHECK(!t.MovedAt());
	t.Sample({ 101, 0, 0 }, 0.1f, 0.2f);  // a throw: 1000 units a second
	t.Sample({ 101, 0, 0 }, 0.1f, 0.3f);
	t.Sample({ NaN, 0, 0 }, 0.1f, 0.4f);  // never taken
	CHECK(t.Seen());
	CHECK(Near(t.Moved(), 101.0f));
	CHECK(Near(t.Path(), 101.0f));
	CHECK(Near(t.Peak(), 1000.0f, 0.5f));
	REQUIRE(t.MovedAt().has_value());
	CHECK(Near(*t.MovedAt(), 0.2f));
	CHECK(Near(t.Last(), { 101, 0, 0 }));
}
