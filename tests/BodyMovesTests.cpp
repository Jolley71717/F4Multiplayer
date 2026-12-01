// How corpses lie, shared (GitHub #661): the server's book and places of bodies (common/BodyMovers.h), the wire's checks
// of the body messages, the session file's table of them, the game-free rules of src/game/BodyShare.h (the pose maths,
// the rest watch, knocks, the rests a receiver waits with, spawns' corpse links), and the server end to end: a death's
// rest from its reporter alone, a hand's rest over it, the catch-up, a spawn's body.

#include "ServerFixture.h"

#include "BodyMovers.h"
#include "SessionFile.h"
#include "game/BodyShare.h"

#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Clock = std::chrono::steady_clock;
	using BodyShare::Pose;
	using BodyShare::Quat;
	using BodyShare::Vec3;
	using Verdict = ObjectMovers::Verdict;
	using Packets = std::vector<std::vector<std::uint8_t>>;
	namespace Kind = Protocol::BodyRestKind;

	constexpr std::uint32_t RAIDER = 0x0001B001;   // a plugin's NPC
	constexpr std::uint32_t RAIDER2 = 0x0001B002;
	constexpr std::uint32_t SPAWN = 0xFF00B001;    // a spawn id
	constexpr std::uint32_t RAIDER_BASE = 0x0001A7B0;
	constexpr std::uint32_t SANCTUARY = 0x0000003C;  // a worldspace
	const std::uint32_t     COM = Protocol::BoneHash("COM");
	const std::uint32_t     SPINE = Protocol::BoneHash("SPINE2");
	const std::uint32_t     HEAD = Protocol::BoneHash("Head");
	const std::uint32_t     HAND = Protocol::BoneHash("RArm_Hand");

	bool Near(float a_a, float a_b, float a_within = 0.01f) { return std::fabs(a_a - a_b) <= a_within; }
	bool Near(const Vec3& a_a, const Vec3& a_b, float a_within = 0.01f)
	{
		return Near(a_a[0], a_b[0], a_within) && Near(a_a[1], a_b[1], a_within) && Near(a_a[2], a_b[2], a_within);
	}
	bool Same(const Quat& a_a, const Quat& a_b, float a_within = 1.0e-3f) { return BodyShare::Angle(a_a, a_b) <= a_within; }

	Quat Yaw(float a_radians) { return { 0.0f, 0.0f, std::sin(a_radians / 2.0f), std::cos(a_radians / 2.0f) }; }
	Quat Roll(float a_radians) { return { std::sin(a_radians / 2.0f), 0.0f, 0.0f, std::cos(a_radians / 2.0f) }; }

	Protocol::BodyHold Hold(std::uint32_t a_ref, std::uint32_t a_sequence, std::uint32_t a_base = 0)
	{
		return { .refId = a_ref, .base = a_base, .sequence = a_sequence, .bone = SPINE, .offset = { 0, 70, 40 } };
	}

	Protocol::BodyRest Rest(std::uint32_t a_ref, std::uint8_t a_kind, Vec3 a_at = { 100, 200, 30 }, std::uint32_t a_base = 0)
	{
		Protocol::BodyRest rest{ .refId = a_ref, .base = a_base, .kind = a_kind, .worldspace = SANCTUARY, .rootBone = COM, .position = a_at };
		rest.bones = { { SPINE, { 12, 0, 3 }, { 0, 0, 0, 1 } }, { HEAD, { 45, -2, 1 }, { 0, 0, 0.38268343f, 0.9238795f } } };
		return rest;
	}

	// A lying corpse: the root (COM) at a_at turned by a_turn, three more bones about it.
	std::vector<BodyShare::BonePose> Corpse(Vec3 a_at, Quat a_turn = {})
	{
		const Pose root{ a_turn, a_at };
		return { { COM, root }, { SPINE, BodyShare::Compose(root, Pose{ Yaw(0.2f), { 15, 0, 2 } }) }, { HEAD, BodyShare::Compose(root, Pose{ Roll(0.4f), { 50, 3, 0 } }) },
			{ HAND, BodyShare::Compose(root, Pose{ Yaw(-0.7f), { 20, 35, -1 } }) } };
	}
}

// --- the server's book and places ---------------------------------------------------------------------------------

TEST("body movers: the first grab of a body wins; the other is refused and told the holder's hold; a let-go is only its holder's")
{
	BodyMovers::Book book;
	const auto       t = Clock::now();
	CHECK(book.Hold(Hold(RAIDER, 1), 1, t) == Verdict::kRelay);
	CHECK(book.Hold(Hold(RAIDER, 1), 2, t + 10ms) == Verdict::kRefused);
	const auto holder = book.Holder(RAIDER, t + 10ms);
	REQUIRE(holder);
	CHECK(holder->playerId == 1);
	CHECK(holder->bone == SPINE);
	CHECK(book.Rest(Rest(RAIDER, Kind::kRest), 2, t + 20ms) == Verdict::kRefused);
	CHECK(book.Rest(Rest(RAIDER2, Kind::kLetGo), 2, t + 20ms) == Verdict::kRefused);  // nobody let go of what they weren't holding
	CHECK(book.Rest(Rest(RAIDER, Kind::kLetGo), 1, t + 30ms) == Verdict::kRelay);
	CHECK(book.Owner(RAIDER, t + 30ms) == 1);  // flying from their hands: theirs still
	CHECK(book.Owner(RAIDER, t + 30ms + ObjectMovers::FLIGHT) == 0);
	// A leaver's bodies are nobody's; a forgotten body too.
	CHECK(book.Hold(Hold(RAIDER2, 1), 2, t) == Verdict::kRelay);
	book.Leave(2);
	CHECK(book.Owner(RAIDER2, t) == 0);
	CHECK(book.Hold(Hold(RAIDER2, 1), 2, t) == Verdict::kRelay);
	book.Forget(RAIDER2);
	CHECK(book.Owner(RAIDER2, t) == 0);
}

TEST("body places: a let-go is not kept; the newest rest is, naming nobody; a hand's rest is told apart from a death's")
{
	BodyMovers::Places places(2);
	places.Rested(Rest(RAIDER, Kind::kLetGo));
	CHECK(places.Size() == 0);
	auto death = Rest(RAIDER, Kind::kDeath);
	death.playerId = 3;
	death.sequence = 9;
	places.Rested(death);
	REQUIRE(places.Find(RAIDER));
	CHECK(places.Find(RAIDER)->playerId == 0);
	CHECK(places.Find(RAIDER)->sequence == 0);
	CHECK(!places.MovedByHand(RAIDER));
	places.Rested(Rest(RAIDER, Kind::kRest, { 1, 2, 3 }));
	CHECK(places.MovedByHand(RAIDER));
	CHECK(Near(places.Find(RAIDER)->position, { 1, 2, 3 }));
	// Past its room the one moved longest ago goes.
	places.Rested(Rest(RAIDER2, Kind::kRest));
	places.Rested(Rest(SPAWN, Kind::kDeath, { 0, 0, 0 }, RAIDER_BASE));
	CHECK(!places.Find(RAIDER));
	CHECK(places.Size() == 2);
	CHECK(places.All().front().refId == RAIDER2);
}

TEST("body movers: a death's rest is its reporter's, once, in the window, never after a hand moved the body")
{
	using BodyMovers::DeathRest;
	CHECK(BodyMovers::JudgeDeathRest(true, true, false) == DeathRest::kTake);
	CHECK(BodyMovers::JudgeDeathRest(false, true, false) == DeathRest::kNotReporter);
	CHECK(BodyMovers::JudgeDeathRest(false, false, true) == DeathRest::kNotReporter);
	CHECK(BodyMovers::JudgeDeathRest(true, false, false) == DeathRest::kLate);
	CHECK(BodyMovers::JudgeDeathRest(true, true, true) == DeathRest::kMoved);
	CHECK(std::string_view{ BodyMovers::Name(DeathRest::kMoved) } == "moved by hand since");
}

TEST("body movers: the spawns that died are kept, the newest MAX, and one whose id is granted again is forgotten")
{
	BodyMovers::DeadSpawns dead;
	dead.Died(RAIDER);  // a plugin's NPC: the session's dead keep those
	CHECK(dead.Size() == 0);
	dead.Died(SPAWN);
	dead.Died(SPAWN);
	CHECK(dead.Contains(SPAWN));
	CHECK(dead.Size() == 1);
	dead.Forget(SPAWN);
	CHECK(!dead.Contains(SPAWN));
	for (std::uint32_t i = 0; i < BodyMovers::DeadSpawns::MAX + 1; ++i) {
		dead.Died(0xFF100000 + i);
	}
	CHECK(dead.Size() == BodyMovers::DeadSpawns::MAX);
	CHECK(!dead.Contains(0xFF100000));
	CHECK(dead.Contains(0xFF100000 + BodyMovers::DeadSpawns::MAX));
}

// --- the wire -----------------------------------------------------------------------------------------------------

TEST("body wire: a rest comes through with its bones' turns to within the wire's grain; a peer's bad one is refused")
{
	const auto restOk = [](const Protocol::BodyRest& a_rest) { return Protocol::DecodeBodyRest(Protocol::Encode(a_rest, Protocol::MessageType::kReportBodyRest)).has_value(); };
	auto       rest = Rest(RAIDER, Kind::kRest);
	rest.rotation = { 0.1f, 0.2f, 0.3f, 0.9273618f };
	const auto back = Protocol::DecodeBodyRest(Protocol::Encode(rest, Protocol::MessageType::kReportBodyRest));
	REQUIRE(back);
	CHECK(back->refId == RAIDER);
	CHECK(back->rootBone == COM);
	CHECK(Near(back->position, rest.position));
	REQUIRE(back->bones.size() == 2);
	CHECK(back->bones[1].bone == HEAD);
	CHECK(Near(back->bones[1].offset, { 45, -2, 1 }));
	for (std::size_t i = 0; i < 4; ++i) {
		CHECK(Near(back->bones[1].rotation[i], rest.bones[1].rotation[i], 1.0e-4f));
	}

	CHECK(restOk(Rest(SPAWN, Kind::kDeath, { 1, 2, 3 }, RAIDER_BASE)));
	CHECK(!restOk(Rest(SPAWN, Kind::kDeath)));  // a spawn's names its base
	CHECK(!restOk(Rest(0, Kind::kRest)));
	CHECK(!restOk(Rest(RAIDER, 3)));
	auto moving = Rest(RAIDER, Kind::kRest);
	moving.velocity = { 1, 0, 0 };
	CHECK(!restOk(moving));  // at rest, moving
	auto thrown = Rest(RAIDER, Kind::kLetGo);
	thrown.velocity = { 0, 300, 50 };
	CHECK(restOk(thrown));
	thrown.velocity = { Protocol::MAX_OBJECT_SPEED * 2, 0, 0 };
	CHECK(!restOk(thrown));
	auto turned = Rest(RAIDER, Kind::kRest);
	turned.rotation = { 0, 0, 0, 2 };
	CHECK(!restOk(turned));
	turned.rotation = { std::numeric_limits<float>::quiet_NaN(), 0, 0, 1 };
	CHECK(!restOk(turned));
	auto far = Rest(RAIDER, Kind::kRest);
	far.bones[0].offset = { Protocol::MAX_BONE_OFFSET + 1, 0, 0 };
	CHECK(!restOk(far));
	auto many = Rest(RAIDER, Kind::kRest);
	many.bones.assign(Protocol::MAX_BODY_BONES, many.bones[0]);
	CHECK(restOk(many));
	// One more is never written; a peer's packet that claims it is refused.
	many.bones.push_back(many.bones[0]);
	auto capped = Protocol::Encode(many, Protocol::MessageType::kReportBodyRest);
	const auto decodedMany = Protocol::DecodeBodyRest(capped);
	REQUIRE(decodedMany.has_value());
	CHECK(decodedMany->bones.size() == Protocol::MAX_BODY_BONES);
	constexpr std::size_t BONE_BYTES = 4 + 3 * 4 + 4 * 2;
	const auto countAt = capped.size() - Protocol::MAX_BODY_BONES * BONE_BYTES - 1;
	REQUIRE(capped[countAt] == Protocol::MAX_BODY_BONES);
	capped[countAt] = static_cast<std::uint8_t>(Protocol::MAX_BODY_BONES + 1);
	capped.insert(capped.end(), capped.end() - BONE_BYTES, capped.end());
	CHECK(!Protocol::DecodeBodyRest(capped));
	auto nowhere = Rest(RAIDER, Kind::kRest);
	nowhere.worldspace = 0;
	CHECK(!restOk(nowhere));
	auto both = Rest(RAIDER, Kind::kRest);
	both.cell = 0x0001F2A3;
	CHECK(!restOk(both));
	auto outside = Rest(RAIDER, Kind::kRest, { 1.0e9f, 0, 0 });
	CHECK(!restOk(outside));
	// Cut short or with bytes over.
	auto bytes = Protocol::Encode(Rest(RAIDER, Kind::kRest), Protocol::MessageType::kReportBodyRest);
	bytes.push_back(0);
	CHECK(!Protocol::DecodeBodyRest(bytes));
	bytes.resize(bytes.size() - 3);
	CHECK(!Protocol::DecodeBodyRest(bytes));
}

TEST("body wire: a hold names a body and a bone within reach of its holder")
{
	const auto holdOk = [](const Protocol::BodyHold& a_hold) { return Protocol::DecodeBodyHold(Protocol::Encode(a_hold, Protocol::MessageType::kReportBodyHold)).has_value(); };
	CHECK(holdOk(Hold(RAIDER, 1)));
	CHECK(holdOk(Hold(SPAWN, 1, RAIDER_BASE)));
	CHECK(!holdOk(Hold(SPAWN, 1)));
	auto far = Hold(RAIDER, 1);
	far.offset = { 0, Protocol::MAX_HOLD_OFFSET * 2, 0 };
	CHECK(!holdOk(far));
	far.offset = { std::numeric_limits<float>::infinity(), 0, 0 };
	CHECK(!holdOk(far));
}

// --- the session file ---------------------------------------------------------------------------------------------

TEST("body places in the session file: kept at layout 48 only when there are any, and refused from an older layout or naming a player")
{
	SessionFile::Snapshot snapshot;
	snapshot.contentHash = 1;
	snapshot.deadActors = { RAIDER };
	auto          plain = SessionFile::Encode(snapshot);
	std::uint16_t version = 0;
	std::memcpy(&version, plain.data() + 4, sizeof(version));
	CHECK(version < SessionFile::BODY_PLACES);
	REQUIRE(SessionFile::Decode(plain));
	CHECK(SessionFile::Decode(plain)->bodyPlaces.empty());

	snapshot.bodyPlaces = { Rest(RAIDER, Kind::kDeath, { 5, 6, 7 }), Rest(RAIDER2, Kind::kRest) };
	CHECK(!snapshot.Empty());
	auto kept = SessionFile::Encode(snapshot);
	std::memcpy(&version, kept.data() + 4, sizeof(version));
	CHECK(version == SessionFile::BODY_PLACES);
	const auto read = SessionFile::Decode(kept);
	REQUIRE(read);
	REQUIRE(read->bodyPlaces.size() == 2);
	CHECK(read->bodyPlaces[0].refId == RAIDER);
	CHECK(read->bodyPlaces[0].kind == Kind::kDeath);
	CHECK(Near(read->bodyPlaces[0].position, { 5, 6, 7 }));
	CHECK(read->bodyPlaces[1].bones.size() == 2);

	const std::uint16_t old = SessionFile::BODY_PLACES - 1;
	std::memcpy(kept.data() + 4, &old, sizeof(old));
	CHECK(!SessionFile::Decode(kept));

	auto named = snapshot;
	named.bodyPlaces[0].playerId = 2;
	CHECK(!SessionFile::Decode(SessionFile::Encode(named)));
	auto spawn = snapshot;
	spawn.bodyPlaces[0] = Rest(SPAWN, Kind::kDeath, {}, RAIDER_BASE);
	CHECK(!SessionFile::Decode(SessionFile::Encode(spawn)));
	auto letGo = snapshot;
	letGo.bodyPlaces[0].kind = Kind::kLetGo;
	CHECK(!SessionFile::Decode(SessionFile::Encode(letGo)));
}

// --- the pose maths -----------------------------------------------------------------------------------------------

TEST("body poses: a turn read from Havok's columns and written back is the same; composing with the inverse is nothing")
{
	const auto turn = BodyShare::Normalized(BodyShare::Mul(Yaw(1.1f), Roll(-2.3f)));
	const auto back = BodyShare::FromColumns(BodyShare::ToColumns(turn));
	CHECK(Same(back, turn));
	for (const float angle : { 0.0f, 0.5f, 3.1f, -3.1f }) {
		CHECK(Same(BodyShare::FromColumns(BodyShare::ToColumns(Roll(angle))), Roll(angle)));  // every branch of the trace
		CHECK(Same(BodyShare::FromColumns(BodyShare::ToColumns(Yaw(angle))), Yaw(angle)));
		const auto pitch = Quat{ 0.0f, std::sin(angle / 2.0f), 0.0f, std::cos(angle / 2.0f) };
		CHECK(Same(BodyShare::FromColumns(BodyShare::ToColumns(pitch)), pitch));
	}
	const auto cols = BodyShare::ToColumns(Yaw(std::numbers::pi_v<float> / 2.0f));
	CHECK(Near(cols[0], { 0, 1, 0 }, 1.0e-5f));  // x goes to y on a quarter turn left
	const Pose pose{ turn, { 10, -20, 30 } };
	const auto none = BodyShare::Compose(BodyShare::Inverse(pose), pose);
	CHECK(Near(none.position, { 0, 0, 0 }, 1.0e-3f));
	CHECK(Same(none.rotation, {}));
	CHECK(Near(BodyShare::Rotate(Yaw(std::numbers::pi_v<float>), { 1, 0, 0 }), { -1, 0, 0 }, 1.0e-5f));
	CHECK(BodyShare::Normalized({ 0, 0, 0, 0 }) == Quat{});
	CHECK(BodyShare::Normalized({ std::numeric_limits<float>::quiet_NaN(), 0, 0, 1 }) == Quat{});
}

TEST("body poses: our copy laid by their rest lies as theirs does, raised by the lift; bones the wire leaves out ride the root's move")
{
	// Their corpse lies at (1000, 2000, 50), turned; ours fell 300 units off and the other way round.
	const auto theirs = Corpse({ 1000, 2000, 50 }, BodyShare::Mul(Yaw(1.2f), Roll(0.3f)));
	auto       ours = Corpse({ 1300, 2100, 40 }, Yaw(-2.0f));
	Protocol::BodyRest rest{ .refId = RAIDER, .kind = Kind::kDeath, .worldspace = SANCTUARY };
	REQUIRE(BodyShare::FillPose(rest, theirs));
	CHECK(rest.rootBone == COM);
	CHECK(rest.bones.size() == 3);
	rest.bones.pop_back();  // the hand is not on the wire: it rides the rigid move
	const auto plan = BodyShare::PlanPlacement(ours, rest);
	REQUIRE(plan.what == BodyShare::Placement::kMove);
	REQUIRE(plan.targets.size() == ours.size());
	CHECK(plan.named == 2);
	CHECK(Near(plan.apart, BodyShare::Distance({ 1300, 2100, 40 }, { 1000, 2000, 50 }), 0.1f));
	const Vec3 lift{ 0, 0, BodyShare::LIFT };
	for (std::size_t i = 0; i < 3; ++i) {
		CHECK(Near(plan.targets[i].position, BodyShare::Add(theirs[i].pose.position, lift), 0.05f));
		CHECK(Same(plan.targets[i].rotation, theirs[i].pose.rotation));
	}
	// The hand keeps its place against our root: our root's pose times its offset there, put on theirs.
	const auto handFromRoot = BodyShare::Compose(BodyShare::Inverse(ours[0].pose), ours[3].pose);
	const auto handThere = BodyShare::Compose(theirs[0].pose, handFromRoot);
	CHECK(Near(plan.targets[3].position, BodyShare::Add(handThere.position, lift), 0.05f));
	CHECK(Same(plan.targets[3].rotation, handThere.rotation));
}

TEST("body poses: within the slack nothing moves; past CORPSE_MOVE_RANGE it is not one body; another skeleton is not laid")
{
	const auto corpse = Corpse({ 1000, 2000, 50 }, Yaw(0.5f));
	Protocol::BodyRest rest{ .refId = RAIDER, .kind = Kind::kRest, .worldspace = SANCTUARY };
	REQUIRE(BodyShare::FillPose(rest, corpse));
	CHECK(BodyShare::PlanPlacement(corpse, rest).what == BodyShare::Placement::kAlready);
	CHECK(BodyShare::PlanPlacement(Corpse({ 1010, 2005, 50 }, Yaw(0.55f)), rest).what == BodyShare::Placement::kAlready);
	CHECK(BodyShare::PlanPlacement(Corpse({ 1030, 2000, 50 }, Yaw(0.5f)), rest).what == BodyShare::Placement::kMove);  // 30 off
	CHECK(BodyShare::PlanPlacement(Corpse({ 1000, 2000, 50 }, Yaw(0.7f)), rest).what == BodyShare::Placement::kMove);  // turned 0.2
	const auto far = BodyShare::PlanPlacement(Corpse({ 1000 + BodyShare::MOVE_RANGE + 10, 2000, 50 }), rest);
	CHECK(far.what == BodyShare::Placement::kFar);
	CHECK(far.targets.empty());
	auto other = rest;
	other.rootBone = Protocol::BoneHash("Root");
	CHECK(BodyShare::PlanPlacement(corpse, other).what == BodyShare::Placement::kNoRoot);
	auto broken = Corpse({ 1000, 2000, 50 });
	broken[2].pose.position[0] = std::numeric_limits<float>::quiet_NaN();
	CHECK(BodyShare::PlanPlacement(broken, rest).what == BodyShare::Placement::kBad);
}

TEST("body poses: the rest a game reports keeps at most MAX_BODY_BONES bones, none far off the root nor twice, and needs a root in the world")
{
	std::vector<BodyShare::BonePose> bones{ { COM, Pose{ {}, { 0, 0, 0 } } } };
	for (std::uint32_t i = 0; i < Protocol::MAX_BODY_BONES + 5; ++i) {
		bones.push_back({ 1000 + i, Pose{ {}, { static_cast<float>(i), 0, 0 } } });
	}
	bones.push_back({ 1000, Pose{ {}, { 3, 3, 3 } } });  // a name twice
	bones.insert(bones.begin() + 1, { 7, Pose{ {}, { Protocol::MAX_BONE_OFFSET + 50, 0, 0 } } });  // a limb torn off
	Protocol::BodyRest rest;
	REQUIRE(BodyShare::FillPose(rest, bones));
	CHECK(rest.bones.size() == Protocol::MAX_BODY_BONES);
	CHECK(std::ranges::none_of(rest.bones, [](const Protocol::BodyBone& a_bone) { return a_bone.bone == 7; }));
	CHECK(std::ranges::count(rest.bones, 1000u, &Protocol::BodyBone::bone) == 1);
	CHECK(Protocol::DecodeBodyRest(Protocol::Encode(Rest(RAIDER, Kind::kRest), Protocol::MessageType::kReportBodyRest)).has_value());
	std::vector<BodyShare::BonePose> lost{ { COM, Pose{ {}, { 1.0e9f, 0, 0 } } } };
	CHECK(!BodyShare::FillPose(rest, lost));
	CHECK(!BodyShare::FillPose(rest, {}));
}

TEST("body poses: a rest whose bones are not our skeleton's (another skeleton's lengths, a bad peer's) moves ours rigidly, never pulled apart")
{
	// Every bone hangs from the root (parent 0): a joint keeps its distance from it, however the body lies.
	const auto withJoints = [](std::vector<BodyShare::BonePose> a_bones) {
		for (std::size_t i = 1; i < a_bones.size(); ++i) {
			a_bones[i].parent = 0;
		}
		return a_bones;
	};
	const auto theirs = withJoints(Corpse({ 1000, 2000, 50 }, Yaw(1.2f)));
	const auto ours = withJoints(Corpse({ 1300, 2100, 40 }, Yaw(-2.0f)));
	Protocol::BodyRest rest{ .refId = RAIDER, .kind = Kind::kDeath, .worldspace = SANCTUARY };
	REQUIRE(BodyShare::FillPose(rest, theirs));

	// The same skeleton in another pose: laid bone for bone.
	const auto same = BodyShare::PlanPlacement(ours, rest);
	REQUIRE(same.what == BodyShare::Placement::kMove);
	CHECK(!same.rigid);
	CHECK(same.named == 3);

	// The head 80 units off the root where ours is 50 (a taller skeleton), or flung 250 off by a bad peer: every bone of
	// ours rides the rigid move that puts our root on theirs, so no joint is stretched.
	for (const float head : { 80.0f, 250.0f }) {
		auto bad = rest;
		const auto it = std::ranges::find(bad.bones, HEAD, &Protocol::BodyBone::bone);
		REQUIRE(it != bad.bones.end());
		const float length = BodyShare::Length(it->offset);
		it->offset = BodyShare::Scale(it->offset, head / length);
		REQUIRE(Protocol::DecodeBodyRest(Protocol::Encode(bad, Protocol::MessageType::kBodyRested)).has_value());  // the wire takes it
		const auto plan = BodyShare::PlanPlacement(ours, bad);
		REQUIRE(plan.what == BodyShare::Placement::kMove);
		CHECK(plan.rigid);
		CHECK(plan.named == 0);
		REQUIRE(plan.targets.size() == ours.size());
		CHECK(Near(plan.targets[0].position, BodyShare::Add(theirs[0].pose.position, { 0, 0, BodyShare::LIFT }), 0.05f));
		const auto carry = BodyShare::Compose(theirs[0].pose, BodyShare::Inverse(ours[0].pose));
		for (std::size_t i = 1; i < ours.size(); ++i) {
			const auto there = BodyShare::Compose(carry, ours[i].pose);
			CHECK(Near(plan.targets[i].position, BodyShare::Add(there.position, { 0, 0, BodyShare::LIFT }), 0.05f));
			CHECK(Near(BodyShare::Distance(plan.targets[i].position, plan.targets[0].position), BodyShare::Distance(ours[i].pose.position, ours[0].pose.position), 0.05f));
		}
	}

	// Within the skeleton's slack (a joint's give, the wire's grain) it is still laid bone for bone.
	auto close = rest;
	const auto spine = std::ranges::find(close.bones, SPINE, &Protocol::BodyBone::bone);
	REQUIRE(spine != close.bones.end());
	spine->offset[0] += BodyShare::SKELETON_SLACK - 1.0f;
	CHECK(!BodyShare::PlanPlacement(ours, close).rigid);

	// With no joints known (parent -1) nothing is judged.
	auto loose = rest;
	std::ranges::find(loose.bones, HEAD, &Protocol::BodyBone::bone)->offset = { 200, 0, 0 };
	CHECK(!BodyShare::PlanPlacement(Corpse({ 1300, 2100, 40 }, Yaw(-2.0f)), loose).rigid);
}

TEST("body poses: only a ragdoll's dynamic bodies are read or laid; keyframed (an animation's) and static (a fixture's) are not")
{
	CHECK(BodyShare::Dynamic(BodyShare::BODY_DYNAMIC));
	CHECK(BodyShare::Dynamic(BodyShare::BODY_DYNAMIC | 0x8));  // active, or asleep (no 0x8): the rig's corpses
	CHECK(!BodyShare::Dynamic(BodyShare::BODY_DYNAMIC | BodyShare::BODY_KEYFRAMED));
	CHECK(!BodyShare::Dynamic(BodyShare::BODY_KEYFRAMED));
	CHECK(!BodyShare::Dynamic(BodyShare::BODY_STATIC));
	CHECK(!BodyShare::Dynamic(0));
}

TEST("body ragdoll: an armed corpse's held weapon (bodies never in the world) is left out, not the whole corpse refused")
{
	using BodyShare::BodyMember;
	using BodyShare::Ragdoll;
	constexpr std::uint32_t DYN = BodyShare::BODY_DYNAMIC;
	int        ragdoll = 0, weapon = 0;  // two physics systems, by address only
	const auto R = static_cast<const void*>(&ragdoll);
	const auto W = static_cast<const void*>(&weapon);
	// The rig's raider of 2026-12-01: COM, spine, a hand, its shotgun (three bodies of the weapon's own system, not in the
	// world while held) under the hand, and a finger body under the weapon's.
	std::vector<BodyMember> raider{
		{ true, R, DYN, -1 },  // 0 COM
		{ true, R, DYN, 0 },   // 1 SPINE2
		{ true, R, DYN, 1 },   // 2 RArm_Hand
		{ false, W, DYN, 2 },  // 3 Weapon
		{ false, W, DYN, 3 },  // 4 P-Barrel
		{ false, W, DYN, 3 },  // 5 ShotgunReceiver
		{ true, R, DYN, 4 },   // 6 a ragdoll body the walk found under the weapon's node
	};
	auto pick = BodyShare::PickRagdoll(raider);
	CHECK(pick.what == Ragdoll::kReady);
	CHECK((pick.kept == std::vector<std::size_t>{ 0, 1, 2, 6 }));
	CHECK((pick.parents == std::vector<std::int32_t>{ -1, 0, 1, 2 }));  // hung on the hand, the nearest kept body above
	CHECK(pick.leftOut == 3);

	// Half of the ragdoll's own system out of the world (loading, unloading): not read, not laid, whatever else is in.
	auto loading = raider;
	loading[1].inWorld = false;
	CHECK(BodyShare::PickRagdoll(loading).what == Ragdoll::kNotYet);
	loading = raider;
	loading[0].inWorld = false;
	CHECK(BodyShare::PickRagdoll(loading).what == Ragdoll::kNotYet);

	// The death's animation still drives the ragdoll (keyframed), or a fixture's mount (static): not yet, as before.
	auto animated = raider;
	animated[2].flags = DYN | BodyShare::BODY_KEYFRAMED;
	CHECK(BodyShare::PickRagdoll(animated).what == Ragdoll::kNotDynamic);
	animated = raider;
	animated[0].flags = BodyShare::BODY_STATIC;
	CHECK(BodyShare::PickRagdoll(animated).what == Ragdoll::kNotDynamic);

	// An item of another system keyframed to its bone, in the world, is left out too; one that is dynamic and in the
	// world is moved with the ragdoll, as every body was before.
	auto keyed = raider;
	keyed[3] = { true, W, DYN | BodyShare::BODY_KEYFRAMED, 2 };
	keyed[4] = { true, W, DYN, 3 };
	pick = BodyShare::PickRagdoll(keyed);
	CHECK(pick.what == Ragdoll::kReady);
	CHECK((pick.kept == std::vector<std::size_t>{ 0, 1, 2, 4, 6 }));
	CHECK((pick.parents == std::vector<std::int32_t>{ -1, 0, 1, 2, 3 }));
	CHECK(pick.leftOut == 2);

	// A corpse with every body its ragdoll's: all kept, parents as walked (the plugin NPCs the rig laid on 2026-11-28).
	const std::vector<BodyMember> bare(raider.begin(), raider.begin() + 3);
	pick = BodyShare::PickRagdoll(bare);
	CHECK(pick.what == Ragdoll::kReady);
	CHECK(pick.kept.size() == 3);
	CHECK(pick.leftOut == 0);

	// Systems not known: each body its own. The root must be in the world; the rest kept when in it and dynamic.
	std::vector<BodyMember> unknown{ { true, nullptr, DYN, -1 }, { false, nullptr, DYN, 0 }, { true, nullptr, DYN, 1 }, { true, nullptr, BodyShare::BODY_KEYFRAMED, 0 } };
	pick = BodyShare::PickRagdoll(unknown);
	CHECK(pick.what == Ragdoll::kReady);
	CHECK((pick.kept == std::vector<std::size_t>{ 0, 2 }));
	CHECK((pick.parents == std::vector<std::int32_t>{ -1, 0 }));
	unknown[0].inWorld = false;
	CHECK(BodyShare::PickRagdoll(unknown).what == Ragdoll::kNotYet);

	// Nothing, or a parent index that points forward or out of the list: no crash, no parent.
	CHECK(BodyShare::PickRagdoll({}).what == Ragdoll::kNotYet);
	const std::vector<BodyMember> bad{ { true, R, DYN, 5 }, { true, R, DYN, 1 }, { true, R, DYN, 99 } };
	pick = BodyShare::PickRagdoll(bad);
	CHECK(pick.what == Ragdoll::kReady);
	CHECK((pick.parents == std::vector<std::int32_t>{ -1, -1, -1 }));
}

// --- come to rest -------------------------------------------------------------------------------------------------

TEST("body rest watch: still for 600 ms is at rest; a slow slide is not; ten seconds is enough; never before the fall's minimum")
{
	const auto t = Clock::now();
	{
		BodyShare::RestWatch watch{ t };
		CHECK(!watch.Look(Pose{ {}, { 0, 0, 0 } }, t));
		CHECK(!watch.Look(Pose{ {}, { 0.5f, 0, 0 } }, t + 300ms));
		CHECK(watch.Look(Pose{ {}, { 0.9f, 0, 0 } }, t + 600ms));
	}
	{
		BodyShare::RestWatch watch{ t };
		bool                 rested = false;
		for (int i = 0; i < 40 && !rested; ++i) {
			rested = watch.Look(Pose{ {}, { 0.6f * static_cast<float>(i), 0, 0 } }, t + i * 100ms);  // under a unit a look, on and on
		}
		CHECK(!rested);
		CHECK(!watch.Look(Pose{ Roll(0.05f), { 24, 0, 0 } }, t + 4100ms));  // and turned
		CHECK(watch.Look(Pose{ Roll(0.05f), { 24, 0, 0 } }, t + 4700ms));
	}
	{
		BodyShare::RestWatch watch{ t };
		bool                 rested = false;
		for (int i = 0; i < 99; ++i) {
			rested = rested || watch.Look(Pose{ {}, { 5.0f * static_cast<float>(i), 0, 0 } }, t + i * 100ms);
		}
		CHECK(!rested);
		CHECK(watch.Look(Pose{ {}, { 600, 0, 0 } }, t + BodyShare::REST_GIVE_UP));
	}
	{
		BodyShare::RestWatch watch{ t, BodyShare::DEATH_FALL };
		CHECK(!watch.Look(Pose{}, t));
		CHECK(!watch.Look(Pose{}, t + 1s));  // still, but in its dying animation
		CHECK(watch.Look(Pose{}, t + BodyShare::DEATH_FALL));
	}
}

TEST("body knocks: a corpse's first rest is only where it lies; one our player moved is said where it came to rest, one nothing of ours moved is not")
{
	BodyShare::Knocks knocks;
	const auto        t = Clock::now();
	using Look = BodyShare::Knocks::Look;
	const auto scan = [&](std::uint32_t a_local, Vec3 a_at, bool a_near, Clock::time_point a_when, bool a_busy = false) {
		const std::array looks{ Look{ .local = a_local, .root = Pose{ {}, a_at }, .near = a_near, .busy = a_busy } };
		return knocks.Scan(looks, a_when);
	};
	// Loaded, settling: nothing said, however it moves.
	CHECK(scan(RAIDER, { 0, 0, 0 }, true, t).empty());
	CHECK(scan(RAIDER, { 30, 0, 0 }, true, t + 250ms).empty());
	CHECK(scan(RAIDER, { 30, 0, 0 }, true, t + 500ms).empty());
	CHECK(scan(RAIDER, { 30, 0, 0 }, true, t + 1000ms).empty());  // at rest now: where it lies
	// Our player drags it 300 units, then lets it lie.
	auto when = t + 1250ms;
	for (int i = 1; i <= 6; ++i, when += 250ms) {
		CHECK(scan(RAIDER, { 30.0f + 50.0f * static_cast<float>(i), 0, 0 }, true, when).empty());
	}
	CHECK(scan(RAIDER, { 330, 0, 0 }, false, when).empty());
	const auto said = scan(RAIDER, { 330, 0, 0 }, false, when + 700ms);
	REQUIRE(said.size() == 1);
	CHECK(said[0] == RAIDER);
	// It slides with nothing of ours by it: not ours to say.
	CHECK(scan(RAIDER, { 360, 0, 0 }, false, when + 1s).empty());
	CHECK(scan(RAIDER, { 360, 0, 0 }, false, when + 2s).empty());
	// Shot by our player a moment before it moves: ours.
	knocks.Hit(RAIDER, when + 2100ms);
	CHECK(scan(RAIDER, { 400, 0, 0 }, false, when + 2200ms).empty());
	CHECK(scan(RAIDER, { 400, 0, 0 }, false, when + 2900ms).size() == 1);
	// A friend's rest put it here: its settling, our player by it or not, is not ours for a while.
	knocks.Placed(RAIDER, when + 3s);
	CHECK(scan(RAIDER, { 404, 0, 0 }, true, when + 3s).empty());
	CHECK(scan(RAIDER, { 404, 0, 0 }, true, when + 3700ms).empty());
	CHECK(scan(RAIDER, { 440, 0, 0 }, true, when + 3800ms).empty());
	CHECK(scan(RAIDER, { 440, 0, 0 }, true, when + 4500ms).empty());  // within the quiet
	// Busy (a death watch on it): never said.
	CHECK(scan(RAIDER2, { 0, 0, 0 }, true, t, true).empty());
	CHECK(scan(RAIDER2, { 90, 0, 0 }, true, t + 2s, true).empty());
	CHECK(BodyShare::Near({ 0, 0, 0 }, { 100, 100, 150 }));
	CHECK(!BodyShare::Near({ 0, 0, 0 }, { 150, 100, 0 }));
	CHECK(!BodyShare::Near({ 0, 0, 0 }, { 0, 0, 250 }));
}

// --- what a receiver keeps ----------------------------------------------------------------------------------------

TEST("body receiver: a body's newest rest waits; a death's after a hand's is dropped; a let-go is not laid; past its room the oldest goes")
{
	BodyShare::Receiver receiver;
	using Heard = BodyShare::Receiver::Heard;
	CHECK(receiver.Hear(Rest(RAIDER, Kind::kDeath)) == Heard::kTaken);
	CHECK(receiver.Hear(Rest(RAIDER, Kind::kRest, { 1, 2, 3 })) == Heard::kTaken);
	CHECK(receiver.Waiting() == 1);
	CHECK(Near(receiver.Find(RAIDER)->position, { 1, 2, 3 }));
	CHECK(receiver.Hear(Rest(RAIDER, Kind::kDeath)) == Heard::kAfterHand);
	CHECK(Near(receiver.Find(RAIDER)->position, { 1, 2, 3 }));
	CHECK(receiver.Hear(Rest(RAIDER2, Kind::kLetGo)) == Heard::kLetGo);
	CHECK(!receiver.Find(RAIDER2));
	receiver.Erase(RAIDER);  // laid
	CHECK(receiver.Waiting() == 0);
	CHECK(receiver.Hear(Rest(RAIDER, Kind::kDeath)) == Heard::kAfterHand);  // still: a hand moved it
	receiver.Forget(RAIDER);  // alive again: its next death is news
	CHECK(receiver.Hear(Rest(RAIDER, Kind::kDeath)) == Heard::kTaken);
	for (std::uint32_t i = 0; i < BodyShare::MAX_WAITING; ++i) {
		receiver.Hear(Rest(0x00020000 + i, Kind::kRest));
	}
	CHECK(receiver.Waiting() == BodyShare::MAX_WAITING);
	CHECK(receiver.Dropped() == 1);
	CHECK(!receiver.Find(RAIDER));
	CHECK(receiver.Refs().front() == 0x00020000);
	receiver.Clear();
	CHECK(receiver.Waiting() == 0);
}

TEST("body corpse links: a spawn's corpse by its id and base, one id per corpse, the newest MAX")
{
	BodyShare::CorpseLinks links;
	links.Add(RAIDER, 0xFF000801, RAIDER_BASE);  // not a spawn id
	links.Add(SPAWN, 0xFF000801, 0);             // no base
	CHECK(links.Size() == 0);
	links.Add(SPAWN, 0xFF000801, RAIDER_BASE);
	REQUIRE(links.Find(SPAWN));
	CHECK(links.Find(SPAWN)->local == 0xFF000801);
	CHECK(links.IdOf(0xFF000801) == SPAWN);
	links.Add(SPAWN + 1, 0xFF000801, RAIDER_BASE);  // the same corpse under another id: the newest
	CHECK(!links.Find(SPAWN));
	CHECK(links.IdOf(0xFF000801) == SPAWN + 1);
	links.Forget(SPAWN + 1);
	CHECK(links.Size() == 0);
	for (std::uint32_t i = 0; i < BodyShare::CorpseLinks::MAX + 1; ++i) {
		links.Add(0xFF200000 + i, 0xFF300000 + i, RAIDER_BASE);
	}
	CHECK(links.Size() == BodyShare::CorpseLinks::MAX);
	CHECK(!links.Find(0xFF200000));
}

// --- the server end to end ----------------------------------------------------------------------------------------

namespace
{
	auto DeathPacket(std::uint32_t a_ref, Vec3 a_at = { 100, 200, 30 })
	{
		return Protocol::Encode(Protocol::ActorDeath{ .refId = a_ref, .x = a_at[0], .y = a_at[1], .z = a_at[2] }, MT::kReportDeath);
	}
	auto HoldPacket(const Protocol::BodyHold& a_hold) { return Protocol::Encode(a_hold, MT::kReportBodyHold); }
	auto RestPacket(const Protocol::BodyRest& a_rest) { return Protocol::Encode(a_rest, MT::kReportBodyRest); }
	auto Helds(const Packets& a_packets) { return Decoded(a_packets, MT::kBodyHeld, [](auto a_data) { return Protocol::DecodeBodyHold(a_data); }); }
	auto Resteds(const Packets& a_packets) { return Decoded(a_packets, MT::kBodyRested, [](auto a_data) { return Protocol::DecodeBodyRest(a_data); }); }
}

TEST("body server: a death's rest from its reporter goes to the others and is kept for a joiner; anyone else's, a second, a late one or a living NPC's is dropped")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	// No death yet: nobody's body.
	f.fake->Deliver(1, RestPacket(Rest(RAIDER, Kind::kDeath)));
	f.fake->Deliver(1, HoldPacket(Hold(RAIDER, 1)));
	CHECK(Resteds(Received(f, 2)).empty());
	CHECK(Helds(Received(f, 2)).empty());

	f.fake->Deliver(1, DeathPacket(RAIDER));
	f.fake->Deliver(1, DeathPacket(RAIDER2));
	Clear(f, { 1, 2 });
	f.fake->Deliver(2, RestPacket(Rest(RAIDER, Kind::kDeath, { 900, 900, 0 })));  // Bob didn't report it
	CHECK(Resteds(Received(f, 1)).empty());
	f.fake->Deliver(1, RestPacket(Rest(RAIDER, Kind::kDeath, { 140, 260, 20 })));
	auto rested = Resteds(Received(f, 2));
	REQUIRE(rested.size() == 1);
	CHECK(rested[0].playerId == alice);
	CHECK(rested[0].kind == Kind::kDeath);
	CHECK(Near(rested[0].position, { 140, 260, 20 }));
	CHECK(Resteds(Received(f, 1)).empty());  // not back to her
	f.fake->Deliver(1, RestPacket(Rest(RAIDER, Kind::kDeath, { 500, 500, 0 })));  // once
	CHECK(Resteds(Received(f, 2)).empty());

	f.Advance(std::chrono::duration_cast<std::chrono::milliseconds>(Protocol::CORPSE_REST_WINDOW) + 1s);
	f.fake->Deliver(1, RestPacket(Rest(RAIDER2, Kind::kDeath)));  // too late
	CHECK(Resteds(Received(f, 2)).empty());

	JoinAs(f, 3, "Carol");
	const auto received = Received(f, 3);
	const auto places = Resteds(received);
	REQUIRE(places.size() == 1);
	CHECK(places[0].refId == RAIDER);
	CHECK(places[0].playerId == 0);
	CHECK(Near(places[0].position, { 140, 260, 20 }));
	// The death's place the catch-up gives first is where the corpse lies now.
	const auto deaths = Decoded(received, MT::kActorDied, [](auto a_data) { return Protocol::DecodeActorDeath(a_data); });
	const auto placed = std::ranges::find(deaths, RAIDER, &Protocol::ActorDeath::refId);
	REQUIRE(placed != deaths.end());
	CHECK(Near(placed->x, 140.0f));
	CHECK(Near(placed->y, 260.0f));
}

TEST("body server: a hand's move after the death is the body's rest from then on; the death's rest after it is dropped")
{
	Fixture    f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, DeathPacket(RAIDER));
	Clear(f, { 1, 2 });

	// Bob drags the corpse before Alice's game said where it fell.
	f.fake->Deliver(2, HoldPacket(Hold(RAIDER, 1)));
	auto helds = Helds(Received(f, 1));
	REQUIRE(helds.size() == 1);
	CHECK(helds[0].playerId == bob);
	f.fake->Deliver(1, HoldPacket(Hold(RAIDER, 1)));  // her grab: refused, told his
	helds = Helds(Received(f, 1));
	REQUIRE(helds.size() == 1);
	CHECK(helds[0].playerId == bob);
	CHECK(Helds(Received(f, 2)).empty());
	f.fake->Deliver(2, RestPacket(Rest(RAIDER, Kind::kLetGo)));
	f.fake->Deliver(2, RestPacket(Rest(RAIDER, Kind::kRest, { 400, 200, 30 })));
	auto rested = Resteds(Received(f, 1));
	REQUIRE(rested.size() == 2);
	CHECK(rested[0].kind == Kind::kLetGo);
	CHECK(rested[1].kind == Kind::kRest);
	f.fake->Deliver(1, RestPacket(Rest(RAIDER, Kind::kDeath, { 140, 260, 20 })));
	CHECK(Resteds(Received(f, 2)).empty());

	// A rest of hers while his still holds is refused and answered with his.
	f.fake->Deliver(1, RestPacket(Rest(RAIDER, Kind::kRest, { 0, 0, 0 })));
	rested = Resteds(Received(f, 1));
	REQUIRE(rested.size() == 1);
	CHECK(rested[0].playerId == bob);
	CHECK(Near(rested[0].position, { 400, 200, 30 }));

	JoinAs(f, 3, "Carol");
	const auto places = Resteds(Received(f, 3));
	REQUIRE(places.size() == 1);
	CHECK(places[0].kind == Kind::kRest);
	CHECK(Near(places[0].position, { 400, 200, 30 }));
}

TEST("body server: a spawn's body is the session's from its death until its id is granted again; its place is never caught up")
{
	constexpr std::uint32_t COMMONWEALTH = SANCTUARY;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Protocol::Encode(Protocol::Spawn{ 0, SPAWN, RAIDER_BASE, 0, COMMONWEALTH, 1230.0f, 2100.0f, 0.0f, 0.0f }, MT::kReportSpawn));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, RestPacket(Rest(SPAWN, Kind::kRest, {}, RAIDER_BASE)));  // alive: no body
	CHECK(Resteds(Received(f, 2)).empty());

	f.fake->Deliver(1, DeathPacket(SPAWN));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, RestPacket(Rest(SPAWN, Kind::kDeath, { 1240, 2110, 5 }, RAIDER_BASE)));
	auto rested = Resteds(Received(f, 2));
	REQUIRE(rested.size() == 1);
	CHECK(rested[0].refId == SPAWN);
	CHECK(rested[0].base == RAIDER_BASE);
	f.fake->Deliver(2, RestPacket(Rest(SPAWN, Kind::kRest, { 1300, 2110, 5 }, RAIDER_BASE)));  // Bob kicks it
	CHECK(Resteds(Received(f, 1)).size() == 1);

	JoinAs(f, 3, "Carol");
	CHECK(Resteds(Received(f, 3)).empty());  // no copy of a dead spawn in her game

	// The id given to a new spawn: its old body is nobody's to move.
	f.fake->Deliver(2, Protocol::Encode(Protocol::Spawn{ 0, SPAWN, RAIDER_BASE, 0, COMMONWEALTH, 50.0f, 60.0f, 0.0f, 0.0f }, MT::kReportSpawn));
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(1, RestPacket(Rest(SPAWN, Kind::kRest, { 1350, 2110, 5 }, RAIDER_BASE)));
	CHECK(Resteds(Received(f, 2)).empty());
}

TEST("body server: how each corpse lies is saved with the session while its death lasts, and caught up after a restart")
{
	const TempSessionFile file;
	Server::Options       options;
	options.sessionFile = file.path.string();
	{
		Fixture f{ options };
		JoinAs(f, 1, "Alice", 0xA11CE);
		f.fake->Deliver(1, DeathPacket(RAIDER));
		f.fake->Deliver(1, RestPacket(Rest(RAIDER, Kind::kDeath, { -50, 20, 4 })));
		Clear(f, { 1 });
	}  // stopping saves
	{
		Fixture f{ options };
		JoinAs(f, 2, "Bob");
		const auto places = Resteds(Received(f, 2));
		REQUIRE(places.size() == 1);
		CHECK(places[0].refId == RAIDER);
		CHECK(places[0].playerId == 0);
		CHECK(places[0].kind == Kind::kDeath);
		CHECK(Near(places[0].position, { -50, 20, 4 }));
		CHECK(places[0].bones.size() == 2);
	}
}

TEST("body server: holds and rests on budgets of their own; nothing from a player not yet welcomed; a leaver's hold is over")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, DeathPacket(RAIDER));
	Clear(f, { 1, 2 });
	for (std::uint32_t i = 1; i <= 100; ++i) {
		f.fake->Deliver(1, HoldPacket(Hold(RAIDER, i)));
	}
	const auto relayed = Helds(Received(f, 2)).size();
	CHECK(relayed >= 1);
	CHECK(relayed <= 2 * static_cast<std::size_t>(Protocol::HOLDS_PER_SECOND));  // a second may turn over meanwhile

	f.fake->Connect(3);
	f.fake->Deliver(3, HoldPacket(Hold(RAIDER, 1)));
	CHECK(Helds(Received(f, 2)).empty());

	// Alice leaves holding the corpse: Bob may grab it at once.
	f.fake->Drop(1);
	JoinAs(f, 4, "Carol");
	Clear(f, { 2, 4 });
	f.fake->Deliver(2, HoldPacket(Hold(RAIDER, 1)));
	CHECK(Helds(Received(f, 4)).size() == 1);
	// His rests: a burst, then a few a second.
	for (int i = 0; i < 100; ++i) {
		f.fake->Deliver(2, RestPacket(Rest(RAIDER, Kind::kRest, { static_cast<float>(i), 0, 0 })));
	}
	const auto taken = Resteds(Received(f, 4)).size();
	CHECK(taken >= 1);
	CHECK(taken < 100);
}
