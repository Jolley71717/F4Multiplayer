#pragma once

#include "Protocol.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// The game-free half of sharing how a corpse lies (BodyMoves.cpp, GitHub #661), tested in tests/BodyMovesTests.cpp: the pose
// maths, the rest a game reports (the root bone's pose in the world and every other bone's relative to it), how a receiver
// lays its copy in that pose (one rigid move of the whole ragdoll that takes its root onto theirs, then each bone the wire
// names put where the sender's lies), when a corpse has come to rest, which corpses our game moved (a knock), and the rests
// that wait for a corpse our game hasn't loaded yet. The server's half is common/BodyMovers.h.
namespace BodyShare
{
	using Vec3 = std::array<float, 3>;
	using Clock = std::chrono::steady_clock;

	// ---- poses ----

	struct Quat
	{
		float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;

		bool operator==(const Quat&) const = default;
	};

	inline Vec3  Add(const Vec3& a_a, const Vec3& a_b) { return { a_a[0] + a_b[0], a_a[1] + a_b[1], a_a[2] + a_b[2] }; }
	inline Vec3  Sub(const Vec3& a_a, const Vec3& a_b) { return { a_a[0] - a_b[0], a_a[1] - a_b[1], a_a[2] - a_b[2] }; }
	inline Vec3  Scale(const Vec3& a_v, float a_s) { return { a_v[0] * a_s, a_v[1] * a_s, a_v[2] * a_s }; }
	inline Vec3  Cross(const Vec3& a_a, const Vec3& a_b) { return { a_a[1] * a_b[2] - a_a[2] * a_b[1], a_a[2] * a_b[0] - a_a[0] * a_b[2], a_a[0] * a_b[1] - a_a[1] * a_b[0] }; }
	inline float Length(const Vec3& a_v) { return std::sqrt(a_v[0] * a_v[0] + a_v[1] * a_v[1] + a_v[2] * a_v[2]); }
	inline float Distance(const Vec3& a_a, const Vec3& a_b) { return Length(Sub(a_a, a_b)); }
	inline bool  Finite(const Vec3& a_v) { return std::isfinite(a_v[0]) && std::isfinite(a_v[1]) && std::isfinite(a_v[2]); }
	inline bool  Finite(const Quat& a_q) { return std::isfinite(a_q.x) && std::isfinite(a_q.y) && std::isfinite(a_q.z) && std::isfinite(a_q.w); }

	inline Quat Mul(const Quat& a_a, const Quat& a_b)
	{
		return { a_a.w * a_b.x + a_a.x * a_b.w + a_a.y * a_b.z - a_a.z * a_b.y, a_a.w * a_b.y - a_a.x * a_b.z + a_a.y * a_b.w + a_a.z * a_b.x,
			a_a.w * a_b.z + a_a.x * a_b.y - a_a.y * a_b.x + a_a.z * a_b.w, a_a.w * a_b.w - a_a.x * a_b.x - a_a.y * a_b.y - a_a.z * a_b.z };
	}

	inline Quat Conjugate(const Quat& a_q) { return { -a_q.x, -a_q.y, -a_q.z, a_q.w }; }

	// Of length 1; no turn at all for one that is not finite or has no length.
	inline Quat Normalized(const Quat& a_q)
	{
		const float length = std::sqrt(a_q.x * a_q.x + a_q.y * a_q.y + a_q.z * a_q.z + a_q.w * a_q.w);
		if (!Finite(a_q) || !std::isfinite(length) || length < 1.0e-6f) {
			return {};
		}
		return { a_q.x / length, a_q.y / length, a_q.z / length, a_q.w / length };
	}

	inline Vec3 Rotate(const Quat& a_q, const Vec3& a_v)
	{
		const Vec3 axis{ a_q.x, a_q.y, a_q.z };
		const auto t = Scale(Cross(axis, a_v), 2.0f);
		return Add(Add(a_v, Scale(t, a_q.w)), Cross(axis, t));
	}

	// The angle (radians, 0 to pi) of the turn that takes one onto the other.
	inline float Angle(const Quat& a_a, const Quat& a_b)
	{
		const auto  a = Normalized(a_a);
		const auto  b = Normalized(a_b);
		const float dot = std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
		return 2.0f * std::acos(std::min(dot, 1.0f));
	}

	inline Quat                 FromArray(const std::array<float, 4>& a_q) { return Normalized({ a_q[0], a_q[1], a_q[2], a_q[3] }); }
	inline std::array<float, 4> ToArray(const Quat& a_q) { return { a_q.x, a_q.y, a_q.z, a_q.w }; }

	// A rotation matrix by its three columns (Havok's hkRotationf: column i is where axis i goes) as a quaternion.
	inline Quat FromColumns(const std::array<Vec3, 3>& a_cols)
	{
		const auto  m = [&](int a_row, int a_col) { return a_cols[a_col][a_row]; };
		const float trace = m(0, 0) + m(1, 1) + m(2, 2);
		Quat        q;
		if (trace > 0.0f) {
			const float s = std::sqrt(trace + 1.0f) * 2.0f;
			q = { (m(2, 1) - m(1, 2)) / s, (m(0, 2) - m(2, 0)) / s, (m(1, 0) - m(0, 1)) / s, 0.25f * s };
		} else if (m(0, 0) > m(1, 1) && m(0, 0) > m(2, 2)) {
			const float s = std::sqrt(1.0f + m(0, 0) - m(1, 1) - m(2, 2)) * 2.0f;
			q = { 0.25f * s, (m(0, 1) + m(1, 0)) / s, (m(0, 2) + m(2, 0)) / s, (m(2, 1) - m(1, 2)) / s };
		} else if (m(1, 1) > m(2, 2)) {
			const float s = std::sqrt(1.0f + m(1, 1) - m(0, 0) - m(2, 2)) * 2.0f;
			q = { (m(0, 1) + m(1, 0)) / s, 0.25f * s, (m(1, 2) + m(2, 1)) / s, (m(0, 2) - m(2, 0)) / s };
		} else {
			const float s = std::sqrt(1.0f + m(2, 2) - m(0, 0) - m(1, 1)) * 2.0f;
			q = { (m(0, 2) + m(2, 0)) / s, (m(1, 2) + m(2, 1)) / s, 0.25f * s, (m(1, 0) - m(0, 1)) / s };
		}
		return Normalized(q);
	}

	inline std::array<Vec3, 3> ToColumns(const Quat& a_q)
	{
		const auto q = Normalized(a_q);
		return { Rotate(q, { 1.0f, 0.0f, 0.0f }), Rotate(q, { 0.0f, 1.0f, 0.0f }), Rotate(q, { 0.0f, 0.0f, 1.0f }) };
	}

	// A rigid transform: turn, then move. In the world, game units.
	struct Pose
	{
		Quat rotation;
		Vec3 position{};

		bool operator==(const Pose&) const = default;
	};

	inline bool Finite(const Pose& a_p) { return Finite(a_p.rotation) && Finite(a_p.position); }

	// a_a after a_b: a_b's pose given in a_a's frame, put in the world.
	inline Pose Compose(const Pose& a_a, const Pose& a_b)
	{
		return { Normalized(Mul(a_a.rotation, a_b.rotation)), Add(a_a.position, Rotate(a_a.rotation, a_b.position)) };
	}

	inline Pose Inverse(const Pose& a_p)
	{
		const auto turn = Conjugate(Normalized(a_p.rotation));
		return { turn, Scale(Rotate(turn, a_p.position), -1.0f) };
	}

	// One bone body of a corpse: its node's name's hash (Protocol::BoneHash) and its pose in the world. parent: the index,
	// in the same list, of the nearest bone above it in the skeleton that has a body (-1: none, or not known).
	struct BonePose
	{
		std::uint32_t bone = 0;
		Pose          pose;
		std::int32_t  parent = -1;
	};

	// A bone body's motion, from hknpBody::m_flags (the probes' reading, BodyProbe::MotionKind): a corpse's are dynamic
	// (the rig: 18 of 18, asleep). One keyframed (an animation drives it: a death animation still playing) or static (a
	// turret's mount) is not a ragdoll's to lay or to read as a rest.
	inline constexpr std::uint32_t BODY_STATIC = 0x1;
	inline constexpr std::uint32_t BODY_DYNAMIC = 0x2;
	inline constexpr std::uint32_t BODY_KEYFRAMED = 0x4;
	[[nodiscard]] constexpr bool Dynamic(std::uint32_t a_flags)
	{
		return (a_flags & BODY_DYNAMIC) != 0 && (a_flags & (BODY_KEYFRAMED | BODY_STATIC)) == 0;
	}

	// ---- which bodies are the ragdoll ----

	// Every node with a physics body under a corpse's 3D, as the skeleton walk finds them (the first is the root, COM): not
	// all of them are its ragdoll. The weapon still in a dead raider's hand has bodies of its own (its NIF's, one physics
	// system) that are never added to the world while it is held (the rig, 2026-12-01: a shotgun's three of 21), and an
	// item's collision can be keyframed to its bone for good. Before, any such body refused the whole corpse: an armed NPC's
	// death was never said, nor any knock of it, nor any friend's rest laid on it.
	struct BodyMember
	{
		bool          inWorld = false;   // added to the cell's physics world
		const void*   system = nullptr;  // the physics system it belongs to (compared, never followed; null: not known)
		std::uint32_t flags = 0;         // hknpBody::m_flags
		std::int32_t  parent = -1;       // the nearest body above it in the walk, by index (-1: none)
	};

	enum class Ragdoll : std::uint8_t
	{
		kReady,       // kept: the bodies to read and lay
		kNotYet,      // the root's system is not (all) in the world: loading, unloading, or not a ragdoll yet
		kNotDynamic,  // the root's system has a keyframed body (the death's animation still plays) or a static one (a fixture)
	};

	struct RagdollPick
	{
		Ragdoll                   what = Ragdoll::kNotYet;
		std::vector<std::size_t>  kept;     // indices into the walk's list, in its order (the root first)
		std::vector<std::int32_t> parents;  // for each kept body, the index in `kept` of the nearest kept body above it, or -1
		std::size_t               leftOut = 0;
	};

	// The corpse's ragdoll: the root's physics system whole (every body of it in the world, and dynamic), plus any other
	// body that is in the world and dynamic (moved with it, as before); every other body is left out (a held weapon's, an
	// item's keyframed to its bone), its children hung on the nearest kept body above. A body whose system is not known is
	// a system of its own. Both games pick the same way, so a rest's bones and a copy's are the same set.
	inline RagdollPick PickRagdoll(std::span<const BodyMember> a_bodies)
	{
		RagdollPick pick;
		if (a_bodies.empty()) {
			return pick;
		}
		const auto& root = a_bodies.front();
		const auto  sameSystem = [&](std::size_t a_index) { return a_index == 0 || (root.system != nullptr && a_bodies[a_index].system == root.system); };
		for (std::size_t i = 0; i < a_bodies.size(); ++i) {
			if (!sameSystem(i)) {
				continue;
			}
			if (!a_bodies[i].inWorld) {
				return pick;  // kNotYet: half a ragdoll in the world is never read nor laid
			}
			if (!Dynamic(a_bodies[i].flags)) {
				pick.what = Ragdoll::kNotDynamic;
				return pick;
			}
		}
		std::vector<std::int32_t> keptAs(a_bodies.size(), -1);
		for (std::size_t i = 0; i < a_bodies.size(); ++i) {
			const auto& body = a_bodies[i];
			if (!sameSystem(i) && !(body.inWorld && Dynamic(body.flags))) {
				++pick.leftOut;
				continue;
			}
			// The nearest kept body above (the walk lists a parent before its children; a bad index is no parent).
			std::int32_t above = body.parent;
			for (std::size_t hops = 0; above >= 0 && hops < a_bodies.size(); ++hops) {
				if (static_cast<std::size_t>(above) >= i) {
					above = -1;
					break;
				}
				if (keptAs[static_cast<std::size_t>(above)] >= 0) {
					break;
				}
				above = a_bodies[static_cast<std::size_t>(above)].parent;
			}
			keptAs[i] = static_cast<std::int32_t>(pick.kept.size());
			pick.kept.push_back(i);
			pick.parents.push_back(above >= 0 && static_cast<std::size_t>(above) < i ? keptAs[static_cast<std::size_t>(above)] : -1);
		}
		pick.what = Ragdoll::kReady;
		return pick;
	}

	// ---- the rest a game reports ----

	// The rest's pose from our corpse's bone bodies, the root first (the first bone body: on a lying corpse the reference,
	// its 3D and that body are one point). Every other bone relative to the root, at most Protocol::MAX_BODY_BONES, none
	// farther than MAX_BONE_OFFSET from it (a torn-off limb is left out) nor twice. False when the root is not finite or
	// not in the world (nothing to report).
	inline bool FillPose(Protocol::BodyRest& a_rest, std::span<const BonePose> a_bones)
	{
		if (a_bones.empty() || !Finite(a_bones[0].pose) || a_bones[0].bone == 0) {
			return false;
		}
		const Pose root{ Normalized(a_bones[0].pose.rotation), a_bones[0].pose.position };
		if (!Protocol::InWorld(root.position[0]) || !Protocol::InWorld(root.position[1]) || !Protocol::InWorld(root.position[2])) {
			return false;
		}
		a_rest.rootBone = a_bones[0].bone;
		a_rest.position = root.position;
		a_rest.rotation = ToArray(root.rotation);
		a_rest.bones.clear();
		const auto toRoot = Inverse(root);
		for (std::size_t i = 1; i < a_bones.size() && a_rest.bones.size() < Protocol::MAX_BODY_BONES; ++i) {
			const auto& bone = a_bones[i];
			if (bone.bone == 0 || bone.bone == a_rest.rootBone || !Finite(bone.pose) ||
				std::ranges::any_of(a_rest.bones, [&](const Protocol::BodyBone& a_kept) { return a_kept.bone == bone.bone; })) {
				continue;
			}
			const auto local = Compose(toRoot, Pose{ Normalized(bone.pose.rotation), bone.pose.position });
			if (!Finite(local) || Length(local.position) > Protocol::MAX_BONE_OFFSET) {
				continue;
			}
			a_rest.bones.push_back({ bone.bone, local.position, ToArray(local.rotation) });
		}
		return true;
	}

	// ---- laying our copy in the pose ----

	inline constexpr float SLACK = 24.0f;        // every bone this close to where the rest has it, and ...
	inline constexpr float SLACK_TURN = 0.1f;    // ... the root turned this little from it: our copy lies so already
	inline constexpr float LIFT = 4.0f;          // a placed body starts this far up, never inside the floor
	inline constexpr float MOVE_RANGE = 4096.0f;  // a rest never pulls a body farther (RemoteEdits::CORPSE_MOVE_RANGE)
	// A bone's place from its parent's is the skeleton's (a ragdoll's joints keep it): one the wire puts farther off or
	// nearer than ours by more than this (units, or this share of ours) is not our skeleton's pose (a skeleton mod in one
	// game only, a torn limb, a bad peer), and the ragdoll's constraints would snap it back with a jolt that can throw the
	// body. Then the whole body is moved rigidly as ours lies, its root onto theirs.
	inline constexpr float SKELETON_SLACK = 8.0f;
	inline constexpr float SKELETON_SHARE = 0.25f;

	enum class Placement : std::uint8_t
	{
		kMove,     // targets: where each of our bone bodies goes
		kAlready,  // within the slack: nothing to move
		kFar,      // farther than MOVE_RANGE from ours: not one body (left alone)
		kNoRoot,   // our corpse has no bone body the rest's root names (another skeleton)
		kBad,      // a pose that is not finite
	};

	struct Plan
	{
		Placement         what = Placement::kBad;
		std::vector<Pose> targets;  // one for each of our bones, in their order (kMove only)
		float             apart = 0.0f;  // our root from theirs
		float             turn = 0.0f;
		std::size_t       named = 0;  // of our bones, those the wire named (the rest follow the root's move)
		bool              rigid = false;  // the wire's bones are not our skeleton's: every bone rides the root's move
	};

	// Whether the targets keep every bone as far from its parent as ours lies (SKELETON_SLACK, SKELETON_SHARE).
	inline bool KeepsSkeleton(std::span<const BonePose> a_ours, const std::vector<Pose>& a_targets)
	{
		for (std::size_t i = 0; i < a_ours.size(); ++i) {
			const auto parent = a_ours[i].parent;
			if (parent < 0 || static_cast<std::size_t>(parent) >= a_ours.size() || static_cast<std::size_t>(parent) == i) {
				continue;
			}
			const auto p = static_cast<std::size_t>(parent);
			const float ours = Distance(a_ours[i].pose.position, a_ours[p].pose.position);
			const float theirs = Distance(a_targets[i].position, a_targets[p].position);
			if (!(std::fabs(theirs - ours) <= std::max(SKELETON_SLACK, SKELETON_SHARE * ours))) {
				return false;
			}
		}
		return true;
	}

	// Where each of our corpse's bone bodies (a_ours, any order) goes to lie as a_rest has the body: the root onto the rest's
	// root; each bone the wire names at the rest's root times its pose there (the same skeleton: the constraints are met);
	// any other bone carried by the rigid move that takes our root onto theirs. All raised by LIFT.
	inline Plan PlanPlacement(std::span<const BonePose> a_ours, const Protocol::BodyRest& a_rest)
	{
		Plan       plan;
		const auto root = std::ranges::find(a_ours, a_rest.rootBone, &BonePose::bone);
		if (root == a_ours.end()) {
			plan.what = Placement::kNoRoot;
			return plan;
		}
		const Pose theirs{ FromArray(a_rest.rotation), a_rest.position };
		if (!Finite(theirs) || !std::ranges::all_of(a_ours, [](const BonePose& a_bone) { return Finite(a_bone.pose); })) {
			return plan;
		}
		const Pose ourRoot{ Normalized(root->pose.rotation), root->pose.position };
		plan.apart = Distance(ourRoot.position, theirs.position);
		plan.turn = Angle(ourRoot.rotation, theirs.rotation);
		if (!(plan.apart <= MOVE_RANGE)) {
			plan.what = Placement::kFar;
			return plan;
		}
		const auto carry = Compose(theirs, Inverse(ourRoot));
		float      most = 0.0f;
		plan.targets.reserve(a_ours.size());
		for (const auto& bone : a_ours) {
			Pose to;
			if (&bone == &*root) {
				to = theirs;
			} else if (const auto wire = std::ranges::find(a_rest.bones, bone.bone, &Protocol::BodyBone::bone); wire != a_rest.bones.end() && bone.bone != 0) {
				to = Compose(theirs, Pose{ FromArray(wire->rotation), wire->offset });
				++plan.named;
			} else {
				to = Compose(carry, Pose{ Normalized(bone.pose.rotation), bone.pose.position });
			}
			if (!Finite(to)) {
				plan.targets.clear();
				plan.what = Placement::kBad;
				return plan;
			}
			plan.targets.push_back(to);
		}
		if (plan.named != 0 && !KeepsSkeleton(a_ours, plan.targets)) {
			// Not our skeleton's pose: all of ours as it lies, its root put on theirs (a rigid move keeps every joint).
			plan.rigid = true;
			plan.named = 0;
			for (std::size_t i = 0; i < a_ours.size(); ++i) {
				if (&a_ours[i] != &*root) {
					plan.targets[i] = Compose(carry, Pose{ Normalized(a_ours[i].pose.rotation), a_ours[i].pose.position });
				}
			}
		}
		for (std::size_t i = 0; i < a_ours.size(); ++i) {
			if (!Finite(plan.targets[i])) {
				plan.targets.clear();
				plan.what = Placement::kBad;
				return plan;
			}
			most = std::max(most, Distance(plan.targets[i].position, a_ours[i].pose.position));
		}
		if (most <= SLACK && plan.turn <= SLACK_TURN) {
			plan.targets.clear();
			plan.what = Placement::kAlready;
			return plan;
		}
		for (auto& target : plan.targets) {
			target.position[2] += LIFT;
		}
		plan.what = Placement::kMove;
		return plan;
	}

	// ---- come to rest ----

	inline constexpr float STILL_DISTANCE = 1.0f;  // units the root moves, at most, and ...
	inline constexpr float STILL_TURN = 0.02f;     // ... radians it turns, from where it was when it last moved, ...
	inline constexpr auto  SETTLE_TIME = std::chrono::milliseconds(600);  // ... for this long: at rest
	inline constexpr auto  REST_GIVE_UP = std::chrono::seconds(10);       // then where it is is where it rests

	// Whether a body has come to rest, by looks at its root: still (within STILL_DISTANCE and STILL_TURN of where it was when
	// it last moved, not merely of the last look, so a slow slide is moving) for SETTLE_TIME, or REST_GIVE_UP after the
	// watch began; never before a_minimum after it (a death's fall: the dying animation can hold the body still a moment).
	class RestWatch
	{
	public:
		explicit RestWatch(Clock::time_point a_start, Clock::duration a_minimum = Clock::duration::zero()) :
			start(a_start),
			stillSince(a_start),
			minimum(a_minimum)
		{}

		bool Look(const Pose& a_root, Clock::time_point a_now)
		{
			if (Finite(a_root) && (!seen || Distance(a_root.position, last.position) > STILL_DISTANCE || Angle(a_root.rotation, last.rotation) > STILL_TURN)) {
				seen = true;
				last = a_root;
				stillSince = a_now;
			}
			if (a_now - start < minimum) {
				return false;
			}
			return (seen && a_now - stillSince >= SETTLE_TIME) || a_now - start >= REST_GIVE_UP;
		}

		[[nodiscard]] Clock::time_point Start() const { return start; }

	private:
		Clock::time_point start;
		Clock::time_point stillSince;
		Clock::duration   minimum;
		Pose              last;
		bool              seen = false;
	};

	// A death's rest: the watch starts at the report and lasts no less than this (the fall), well within the server's
	// Protocol::CORPSE_REST_WINDOW with REST_GIVE_UP.
	inline constexpr auto DEATH_FALL = std::chrono::seconds(2);
	static_assert(DEATH_FALL + REST_GIVE_UP < Protocol::CORPSE_REST_WINDOW);

	// ---- knocks: corpses our game moved after their death ----

	inline constexpr float  KNOCK_DISTANCE = 8.0f;   // the root this far from where it lay: moved
	inline constexpr float  KNOCK_TURN = 0.1f;       // or turned this much (radians)
	inline constexpr float  NEAR_DISTANCE = 160.0f;  // our player this close (across) walked into it or dragged it
	inline constexpr float  NEAR_HEIGHT = 200.0f;
	inline constexpr auto   HIT_FOR = std::chrono::seconds(3);           // our player's hit on it (a shot, a blast) makes its move ours this long
	inline constexpr auto   QUIET_AFTER_PLACED = std::chrono::seconds(4);  // a friend's rest put it here: our physics settling it is not ours
	inline constexpr auto   FORGET_AFTER = std::chrono::seconds(3);        // not looked at that long: forgotten
	inline constexpr std::size_t MAX_TRACKED = 64;
	inline constexpr std::size_t MAX_KNOCKS_A_SCAN = 8;

	inline bool Near(const Vec3& a_player, const Vec3& a_body)
	{
		const float dx = a_player[0] - a_body[0], dy = a_player[1] - a_body[1];
		return dx * dx + dy * dy <= NEAR_DISTANCE * NEAR_DISTANCE && std::fabs(a_player[2] - a_body[2]) <= NEAR_HEIGHT;
	}

	// The corpses near our player, looked at a few times a second (Scan): one that something of ours moved (our player
	// stood by it while it moved: a drag with the grab key, a walk through it; or hit it a moment before: a shot, a blast)
	// is said where it came to rest. Its first rest after our game loads it (or after a hand, a death watch or a friend's
	// rest had it) is only where it lies, nothing to say. A body both games knock about (a blast seen in both) is said by
	// both, and the server keeps the first rest (BodyMovers::Book), answering the other with it.
	class Knocks
	{
	public:
		struct Look
		{
			std::uint32_t local = 0;   // our game's reference
			Pose          root;
			bool          near = false;  // our player within Near of it now
			bool          busy = false;  // something else speaks for it now: a death watch, our player's own grab (later)
		};

		std::vector<std::uint32_t> Scan(std::span<const Look> a_looks, Clock::time_point a_now)
		{
			std::vector<std::uint32_t> out;
			for (const auto& look : a_looks) {
				if (!Finite(look.root)) {
					continue;
				}
				auto it = tracked.find(look.local);
				if (it == tracked.end()) {
					if (tracked.size() >= MAX_TRACKED) {
						continue;
					}
					it = tracked.emplace(look.local, Track{ .watch = RestWatch{ a_now } }).first;
				}
				auto& t = it->second;
				t.seenAt = a_now;
				if (look.busy) {
					t.settled = t.moving = t.ours = false;
					t.watch = RestWatch{ a_now };
					continue;
				}
				if (!t.settled) {
					if (t.watch.Look(look.root, a_now)) {
						t.settled = true;
						t.rest = look.root;
					}
					continue;
				}
				const bool ours = look.near || a_now < t.hitUntil;
				if (!t.moving) {
					if (Moved(look.root, t.rest)) {
						t.moving = true;
						t.ours = ours;
						t.watch = RestWatch{ a_now };
						t.watch.Look(look.root, a_now);
					}
					continue;
				}
				t.ours = t.ours || ours;
				if (!t.watch.Look(look.root, a_now)) {
					continue;
				}
				const bool moved = Moved(look.root, t.rest);
				t.moving = false;
				t.rest = look.root;
				if (t.ours && moved && a_now >= t.quietUntil && out.size() < MAX_KNOCKS_A_SCAN) {
					out.push_back(look.local);
				}
				t.ours = false;
			}
			std::erase_if(tracked, [&](const auto& a_entry) { return a_now - a_entry.second.seenAt >= FORGET_AFTER; });
			return out;
		}

		// Our player hit it (a shot, a blast of theirs): its next move is ours.
		void Hit(std::uint32_t a_local, Clock::time_point a_now)
		{
			if (const auto it = tracked.find(a_local); it != tracked.end()) {
				it->second.hitUntil = a_now + HIT_FOR;
			}
		}

		// A friend's rest (or the server's) put it here: where it settles is its rest, and nothing of it is ours for a while.
		void Placed(std::uint32_t a_local, Clock::time_point a_now)
		{
			auto it = tracked.find(a_local);
			if (it == tracked.end()) {
				if (tracked.size() >= MAX_TRACKED) {
					return;
				}
				it = tracked.emplace(a_local, Track{ .watch = RestWatch{ a_now } }).first;
			}
			auto& t = it->second;
			t.settled = t.moving = t.ours = false;
			t.watch = RestWatch{ a_now };
			t.seenAt = a_now;
			t.quietUntil = a_now + QUIET_AFTER_PLACED;
		}

		void Forget(std::uint32_t a_local) { tracked.erase(a_local); }
		void Clear() { tracked.clear(); }
		[[nodiscard]] std::size_t Size() const { return tracked.size(); }

	private:
		static bool Moved(const Pose& a_now, const Pose& a_was)
		{
			return Distance(a_now.position, a_was.position) > KNOCK_DISTANCE || Angle(a_now.rotation, a_was.rotation) > KNOCK_TURN;
		}

		struct Track
		{
			RestWatch         watch;
			Pose              rest;
			bool              settled = false;  // rest is where it lay still
			bool              moving = false;
			bool              ours = false;     // something of ours moved it, this move
			Clock::time_point seenAt{};
			Clock::time_point hitUntil{};
			Clock::time_point quietUntil{};
		};

		std::unordered_map<std::uint32_t, Track> tracked;
	};

	// ---- rests heard ----

	inline constexpr std::size_t MAX_WAITING = 256;
	inline constexpr std::size_t MAX_HANDS_KEPT = 1024;

	// The rests a receiver has to lay its copies in, until each is laid (or never can be): a friend's, or the session's
	// (a catch-up, playerId 0). One body's newest replaces what waited for it. A death's rest heard after a hand's rest of the
	// same body is dropped (the server never sends one, but a catch-up and a live rest can cross): a hand moved it since.
	// A let-go (a friend's throw) is not laid here: its rest follows. Past MAX_WAITING the one heard longest ago goes.
	class Receiver
	{
	public:
		enum class Heard : std::uint8_t
		{
			kTaken,
			kLetGo,
			kAfterHand,
		};

		Heard Hear(const Protocol::BodyRest& a_rest)
		{
			if (Protocol::IsLetGo(a_rest)) {
				return Heard::kLetGo;
			}
			if (a_rest.kind == Protocol::BodyRestKind::kDeath && hands.contains(a_rest.refId)) {
				return Heard::kAfterHand;
			}
			if (a_rest.kind == Protocol::BodyRestKind::kRest && hands.insert(a_rest.refId).second) {
				handOrder.push_back(a_rest.refId);
				while (handOrder.size() > MAX_HANDS_KEPT) {
					hands.erase(handOrder.front());
					handOrder.pop_front();
				}
			}
			Erase(a_rest.refId);
			if (waiting.size() >= MAX_WAITING) {
				waiting.pop_front();
				++dropped;
			}
			waiting.push_back(a_rest);
			return Heard::kTaken;
		}

		// The bodies with a rest waiting, heard longest ago first.
		[[nodiscard]] std::vector<std::uint32_t> Refs() const
		{
			std::vector<std::uint32_t> out;
			out.reserve(waiting.size());
			for (const auto& rest : waiting) {
				out.push_back(rest.refId);
			}
			return out;
		}

		[[nodiscard]] const Protocol::BodyRest* Find(std::uint32_t a_ref) const
		{
			const auto it = std::ranges::find(waiting, a_ref, &Protocol::BodyRest::refId);
			return it == waiting.end() ? nullptr : &*it;
		}

		// Laid, or never to be: no longer waiting.
		void Erase(std::uint32_t a_ref)
		{
			std::erase_if(waiting, [&](const Protocol::BodyRest& a_rest) { return a_rest.refId == a_ref; });
		}

		// The body is no longer the death it was (alive again, or its spawn id names another): nothing of it is kept.
		void Forget(std::uint32_t a_ref)
		{
			Erase(a_ref);
			if (hands.erase(a_ref) != 0) {
				std::erase(handOrder, a_ref);
			}
		}

		void Clear()
		{
			waiting.clear();
			hands.clear();
			handOrder.clear();
		}

		[[nodiscard]] std::size_t   Waiting() const { return waiting.size(); }
		[[nodiscard]] std::uint32_t Dropped() const { return dropped; }

	private:
		std::deque<Protocol::BodyRest>    waiting;
		std::unordered_set<std::uint32_t> hands;  // bodies a hand's rest was heard for
		std::deque<std::uint32_t>         handOrder;
		std::uint32_t                     dropped = 0;
	};

	// ---- spawns' bodies ----

	// A spawn's body by its wire id (Protocol::IsSpawnRef): the server's book of spawns forgets it at its death, so our
	// game keeps the corpse's link for the session (never saved: a spawn id means nothing after a load). Gone when the id
	// is given to a new spawn or the NPC lives again, and the oldest past MAX.
	class CorpseLinks
	{
	public:
		static constexpr std::size_t MAX = 256;

		struct Link
		{
			std::uint32_t local = 0;  // our game's reference
			std::uint32_t base = 0;   // the base every game places the spawn from (the wire's)
		};

		void Add(std::uint32_t a_id, std::uint32_t a_local, std::uint32_t a_base)
		{
			if (!Protocol::IsSpawnRef(a_id) || a_local == 0 || a_base == 0) {
				return;
			}
			Forget(a_id);
			std::erase_if(links, [&](const auto& a_entry) { return a_entry.second.local == a_local; });  // one id per corpse
			std::erase_if(order, [&](std::uint32_t a_other) { return !links.contains(a_other); });
			links[a_id] = { a_local, a_base };
			order.push_back(a_id);
			while (order.size() > MAX) {
				links.erase(order.front());
				order.pop_front();
			}
		}

		[[nodiscard]] std::optional<Link> Find(std::uint32_t a_id) const
		{
			const auto it = links.find(a_id);
			return it == links.end() ? std::nullopt : std::optional{ it->second };
		}

		// The wire id of our corpse, or 0.
		[[nodiscard]] std::uint32_t IdOf(std::uint32_t a_local) const
		{
			for (const auto& [id, link] : links) {
				if (link.local == a_local) {
					return id;
				}
			}
			return 0;
		}

		void Forget(std::uint32_t a_id)
		{
			if (links.erase(a_id) != 0) {
				std::erase(order, a_id);
			}
		}

		void Clear()
		{
			links.clear();
			order.clear();
		}

		[[nodiscard]] std::size_t Size() const { return links.size(); }

	private:
		std::unordered_map<std::uint32_t, Link> links;
		std::deque<std::uint32_t>               order;  // oldest first
	};
}
