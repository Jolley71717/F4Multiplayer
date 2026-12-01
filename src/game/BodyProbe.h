#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The game-free half of the dev channel's `bodies` probes (BodyProbes.cpp): reverse engineering for sharing a body moved by
// hand, live while it is dragged, and knocked by blasts and bumps (GitHub #661). Nothing here touches the game; nothing in
// BodyProbes changes play (dev channel only). What the probes read, and what was found offline in the 1.11.240 executable
// with the community Fallout4.pdb, is in docs/DESIGN.md ("Findings: bodies moved by hand").
namespace BodyProbe
{
	using Vec3 = std::array<float, 3>;

	// A rotation as Havok keeps it (hkRotationf): three columns.
	struct Mat3
	{
		std::array<Vec3, 3> cols{};
	};

	inline bool Finite(const Vec3& a_v) { return std::isfinite(a_v[0]) && std::isfinite(a_v[1]) && std::isfinite(a_v[2]); }
	inline float Length(const Vec3& a_v) { return std::sqrt(a_v[0] * a_v[0] + a_v[1] * a_v[1] + a_v[2] * a_v[2]); }
	inline Vec3  Sub(const Vec3& a_a, const Vec3& a_b) { return { a_a[0] - a_b[0], a_a[1] - a_b[1], a_a[2] - a_b[2] }; }
	inline Vec3  Add(const Vec3& a_a, const Vec3& a_b) { return { a_a[0] + a_b[0], a_a[1] + a_b[1], a_a[2] + a_b[2] }; }
	inline Vec3  Scale(const Vec3& a_v, float a_s) { return { a_v[0] * a_s, a_v[1] * a_s, a_v[2] * a_s }; }

	// ---- arguments ----

	inline std::vector<std::string_view> Split(std::string_view a_text)
	{
		std::vector<std::string_view> out;
		std::size_t                   i = 0;
		while (i < a_text.size()) {
			while (i < a_text.size() && a_text[i] == ' ') {
				++i;
			}
			const auto start = i;
			while (i < a_text.size() && a_text[i] != ' ') {
				++i;
			}
			if (i > start) {
				out.push_back(a_text.substr(start, i - start));
			}
		}
		return out;
	}

	// A form ID in hex (8 digits or fewer), never 0.
	inline std::optional<std::uint32_t> ParseRef(std::string_view a_text)
	{
		std::uint32_t id = 0;
		if (a_text.empty() || a_text.size() > 8) {
			return std::nullopt;
		}
		const auto [end, ec] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), id, 16);
		if (ec != std::errc{} || end != a_text.data() + a_text.size() || id == 0) {
			return std::nullopt;
		}
		return id;
	}

	// A finite number within +-a_limit.
	inline std::optional<float> ParseNumber(std::string_view a_text, float a_limit)
	{
		float value = 0.0f;
		const auto [end, ec] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value);
		if (ec != std::errc{} || end != a_text.data() + a_text.size() || !std::isfinite(value) || std::fabs(value) > a_limit) {
			return std::nullopt;
		}
		return value;
	}

	// How `bodies move` moves a corpse lying still (the plan's RE item 5): a, every bone body by one rigid transform; b, the
	// console's setpos on the reference (what WorldSync::PlaceCorpse does); c, the saved pose (ExtraRagDollData) and the
	// reference's place moved, the corpse turned off (and on again by `bodies enable`).
	enum class MoveMode : char
	{
		kBodies = 'a',
		kSetPos = 'b',
		kRagdollData = 'c',
	};

	inline constexpr float MAX_MOVE = 512.0f;   // units along each axis a probe moves a body
	inline constexpr float MAX_SPEED = 1500.0f;  // units a second a probe drives a bone at
	inline constexpr int   MAX_FRAMES = 300;     // frames a drive or a watch lasts at most (5 s at 60 fps; a watch by seconds)
	inline constexpr float MAX_WATCH_SECONDS = 60.0f;
	inline constexpr float MAX_WATCH_RADIUS = 4000.0f;

	struct MoveArgs
	{
		std::uint32_t ref = 0;
		Vec3          delta{};
		MoveMode      mode = MoveMode::kBodies;
		float         yawDegrees = 0.0f;  // a turn about the root, world up (mode a only)
	};

	// move <ref> <dx> <dy> <dz> [a|b|c] [yawDegrees]
	inline std::optional<MoveArgs> ParseMove(std::span<const std::string_view> a_args, std::string& a_error)
	{
		a_error = "usage: bodies move <refHex> <dx> <dy> <dz> [a|b|c] [yawDeg] (each of dx dy dz within 512, yaw within 180)";
		if (a_args.size() < 4 || a_args.size() > 6) {
			return std::nullopt;
		}
		MoveArgs out;
		const auto ref = ParseRef(a_args[0]);
		if (!ref) {
			return std::nullopt;
		}
		out.ref = *ref;
		for (std::size_t i = 0; i < 3; ++i) {
			const auto d = ParseNumber(a_args[1 + i], MAX_MOVE);
			if (!d) {
				return std::nullopt;
			}
			out.delta[i] = *d;
		}
		if (a_args.size() > 4) {
			if (a_args[4] != "a" && a_args[4] != "b" && a_args[4] != "c") {
				return std::nullopt;
			}
			out.mode = static_cast<MoveMode>(a_args[4][0]);
		}
		if (a_args.size() > 5) {
			const auto yaw = ParseNumber(a_args[5], 180.0f);
			if (!yaw) {
				return std::nullopt;
			}
			out.yawDegrees = *yaw;
		}
		a_error.clear();
		return out;
	}

	// How `bodies drive` steers one bone body each frame: a set velocity, or towards a point the way the plan's receiver
	// steers a friend's dragged body (SteerVelocity).
	struct DriveArgs
	{
		std::uint32_t    ref = 0;
		std::string_view bone;  // a bone node's name, or a part of one ("Spine2"); "-" for the first body
		bool             toPoint = false;
		Vec3             value{};  // the velocity (units a second), or the point (game units)
		int              frames = 60;
	};

	// drive <ref> <bone|-> vel <vx> <vy> <vz> [frames] | drive <ref> <bone|-> to <x> <y> <z> [frames]
	inline std::optional<DriveArgs> ParseDrive(std::span<const std::string_view> a_args, std::string& a_error)
	{
		a_error = "usage: bodies drive <refHex> <bone|-> vel <vx> <vy> <vz> [frames] | bodies drive <refHex> <bone|-> to <x> <y> <z> [frames] (speed within 1500, frames 1-300)";
		if (a_args.size() < 6 || a_args.size() > 7 || (a_args[2] != "vel" && a_args[2] != "to")) {
			return std::nullopt;
		}
		DriveArgs out;
		const auto ref = ParseRef(a_args[0]);
		if (!ref || a_args[1].empty() || a_args[1].size() > 64) {
			return std::nullopt;
		}
		out.ref = *ref;
		out.bone = a_args[1];
		out.toPoint = a_args[2] == "to";
		for (std::size_t i = 0; i < 3; ++i) {
			const auto v = ParseNumber(a_args[3 + i], out.toPoint ? 1.0e7f : MAX_SPEED);
			if (!v) {
				return std::nullopt;
			}
			out.value[i] = *v;
		}
		if (!out.toPoint && Length(out.value) > MAX_SPEED) {
			return std::nullopt;
		}
		if (a_args.size() > 6) {
			const auto n = ParseNumber(a_args[6], static_cast<float>(MAX_FRAMES));
			if (!n || *n < 1.0f || *n != std::floor(*n)) {
				return std::nullopt;
			}
			out.frames = static_cast<int>(*n);
		}
		a_error.clear();
		return out;
	}

	// The velocity that takes a body from a_here to a_target in a_tau seconds, capped at a_cap units a second: what the
	// engine's mouse spring does in effect, and what the plan's receiver does for a friend's dragged body (no teleport, no
	// keyframing: the rest of the ragdoll follows by its constraints).
	inline Vec3 SteerVelocity(const Vec3& a_here, const Vec3& a_target, float a_tau = 0.1f, float a_cap = 600.0f)
	{
		if (!Finite(a_here) || !Finite(a_target) || !(a_tau > 0.0f) || !(a_cap > 0.0f)) {
			return {};
		}
		auto       v = Scale(Sub(a_target, a_here), 1.0f / a_tau);
		const auto speed = Length(v);
		if (speed > a_cap) {
			v = Scale(v, a_cap / speed);
		}
		return v;
	}

	// ---- moving a whole ragdoll by one rigid transform (mode a) ----

	inline Mat3 YawMatrix(float a_radians)
	{
		const float c = std::cos(a_radians), s = std::sin(a_radians);
		// columns of a turn about world up (z)
		return { { Vec3{ c, s, 0.0f }, Vec3{ -s, c, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f } } };
	}

	inline Vec3 Apply(const Mat3& a_m, const Vec3& a_v)
	{
		return Add(Add(Scale(a_m.cols[0], a_v[0]), Scale(a_m.cols[1], a_v[1])), Scale(a_m.cols[2], a_v[2]));
	}

	struct BodyPose
	{
		Mat3 rotation;
		Vec3 position{};
	};

	// The body's pose after the whole skeleton is turned by a_yaw about a_pivot (world up) and moved by a_delta. Every bone
	// moved by the same transform keeps every constraint between them as it was, so nothing should spring apart.
	inline BodyPose RigidMove(const BodyPose& a_body, const Vec3& a_pivot, float a_yaw, const Vec3& a_delta)
	{
		const auto turn = YawMatrix(a_yaw);
		BodyPose   out;
		for (std::size_t i = 0; i < 3; ++i) {
			out.rotation.cols[i] = Apply(turn, a_body.rotation.cols[i]);
		}
		out.position = Add(Add(Apply(turn, Sub(a_body.position, a_pivot)), a_pivot), a_delta);
		return out;
	}

	inline bool Finite(const BodyPose& a_pose)
	{
		return Finite(a_pose.position) && Finite(a_pose.rotation.cols[0]) && Finite(a_pose.rotation.cols[1]) && Finite(a_pose.rotation.cols[2]);
	}

	// What units a transform read through the engine (bhkNPCollisionObject::GetTransform) is in, by its translation against
	// the body's own (hknpBody::m_transform, Havok units): Havok's (the same), the game's (a_hkToBs times it) or neither.
	enum class Units
	{
		kHavok,
		kGame,
		kUnknown,
	};

	inline Units UnitsOf(const Vec3& a_read, const Vec3& a_body, float a_hkToBs)
	{
		if (!Finite(a_read) || !Finite(a_body) || !(a_hkToBs > 1.0f)) {
			return Units::kUnknown;
		}
		const float tolerance = 0.01f * std::max(1.0f, Length(a_body));
		if (Length(Sub(a_read, a_body)) <= tolerance) {
			return Units::kHavok;
		}
		if (Length(Sub(a_read, Scale(a_body, a_hkToBs))) <= tolerance * a_hkToBs) {
			return Units::kGame;
		}
		return Units::kUnknown;
	}

	// ---- reading an engine object's memory (the grab's mouse spring, a body's motion) ----

	inline constexpr std::uint32_t NO_BODY = 0x7FFFFFFF;  // hknpBodyId's invalid value

	struct IdHit
	{
		std::size_t offset = 0;  // in bytes
		std::size_t index = 0;   // in a_ids
	};

	// Where the words hold one of the ids (a body id in the mouse spring, say): every 4-byte-aligned word that equals one.
	// Zero and the invalid id never match.
	inline std::vector<IdHit> FindIds(std::span<const std::uint32_t> a_words, std::span<const std::uint32_t> a_ids)
	{
		std::vector<IdHit> out;
		for (std::size_t w = 0; w < a_words.size(); ++w) {
			if (a_words[w] == 0 || a_words[w] == NO_BODY) {
				continue;
			}
			for (std::size_t i = 0; i < a_ids.size(); ++i) {
				if (a_words[w] == a_ids[i]) {
					out.push_back({ w * 4, i });
					break;
				}
			}
		}
		return out;
	}

	inline float WordFloat(std::uint32_t a_word)
	{
		float f = 0.0f;
		std::memcpy(&f, &a_word, sizeof(f));
		return f;
	}

	struct PointHit
	{
		std::size_t offset = 0;  // in bytes, 16-byte aligned
		Vec3        point{};     // in game units
	};

	// The 16-byte-aligned vectors in the words that, taken as Havok units, lie within a_within game units of a_near: where a
	// mouse spring keeps its target (in front of the player's camera) and the body's pivot in the world, if it keeps one.
	inline std::vector<PointHit> FindPoints(std::span<const std::uint32_t> a_words, const Vec3& a_near, float a_hkToBs, float a_within)
	{
		std::vector<PointHit> out;
		for (std::size_t w = 0; w + 3 <= a_words.size(); w += 4) {
			const Vec3 p = Scale(Vec3{ WordFloat(a_words[w]), WordFloat(a_words[w + 1]), WordFloat(a_words[w + 2]) }, a_hkToBs);
			if (!Finite(p) || Length(p) < 1.0f) {
				continue;  // a zero vector is no place
			}
			if (Length(Sub(p, a_near)) <= a_within) {
				out.push_back({ w * 4, p });
			}
		}
		return out;
	}

	// Where the words hold a vector (x, y, z as three floats in a row, 4-byte aligned) within a_tolerance of a_v: how a
	// body's velocity is found in its motion (hknpMotion), after setting a known one.
	inline std::vector<std::size_t> FindVector(std::span<const std::uint32_t> a_words, const Vec3& a_v, float a_tolerance)
	{
		std::vector<std::size_t> out;
		if (!Finite(a_v) || Length(a_v) < 1.0e-3f) {
			return out;  // a zero vector matches every empty field
		}
		for (std::size_t w = 0; w + 3 <= a_words.size(); ++w) {
			const Vec3 p{ WordFloat(a_words[w]), WordFloat(a_words[w + 1]), WordFloat(a_words[w + 2]) };
			if (Finite(p) && Length(Sub(p, a_v)) <= a_tolerance) {
				out.push_back(w * 4);
			}
		}
		return out;
	}

	// "+00:xxxxxxxx +04:..." for the words.
	inline std::string HexWords(std::span<const std::uint32_t> a_words)
	{
		std::string out;
		for (std::size_t w = 0; w < a_words.size(); ++w) {
			out += std::format("{}+{:02X}:{:08X}", w ? " " : "", w * 4, a_words[w]);
		}
		return out;
	}

	// ---- physics bodies ----

	// hknpCollisionFlags' motion bits (static 1, dynamic 2, keyframed 4; active 8).
	inline std::string_view MotionKind(std::uint32_t a_flags)
	{
		if (a_flags & 0x4) {
			return "keyframed";
		}
		if (a_flags & 0x2) {
			return "dynamic";
		}
		if (a_flags & 0x1) {
			return "static";
		}
		return "none";
	}
	inline bool Active(std::uint32_t a_flags) { return (a_flags & 0x8) != 0; }

	// A bone named on the wire (the plan's bodies messages): FNV-1a over the node's name.
	inline constexpr std::uint32_t BoneHash(std::string_view a_name)
	{
		std::uint32_t h = 0x811C9DC5u;
		for (const char c : a_name) {
			h ^= static_cast<std::uint8_t>(c);
			h *= 0x01000193u;
		}
		return h;
	}

	// Whether a node's name is the bone a probe asked for: "-" takes the first, else the name or a part of it, in any case
	// (skeletons name it "SPINE2", "Spine2" or "Bip01 Spine2").
	inline bool BoneMatches(std::string_view a_name, std::string_view a_asked)
	{
		if (a_asked == "-") {
			return true;
		}
		const auto lower = [](char a_c) { return (a_c >= 'A' && a_c <= 'Z') ? static_cast<char>(a_c - 'A' + 'a') : a_c; };
		return !a_asked.empty() && std::search(a_name.begin(), a_name.end(), a_asked.begin(), a_asked.end(),
									   [&](char a_x, char a_y) { return lower(a_x) == lower(a_y); }) != a_name.end();
	}

	// ---- the engine's gentle let-go (offline RE, 1.11.240) ----

	// Address Library ids found in the 1.11.240 executable (docs/DESIGN.md "Findings: bodies moved by hand"). The two the
	// probes call or read are spelled out again at their REL::ID in BodyProbes.cpp, for tools/addrcheck.ps1.
	inline constexpr std::uint64_t GRAB_START_ID = 2233048;          // fills grabSprings, sets grabType, sends the grab event
	inline constexpr std::uint64_t GRAB_END_ID = 2233050;            // empties grabSprings, clears grabType and grabbedObject
	inline constexpr std::uint64_t GRAB_END_IF_HELD_ID = 2233045;    // `if (grabType != 0) GRAB_END(player)`
	inline constexpr std::uint64_t MOUSE_SPRING_CTOR_ID = 2278513;   // hknpBSMouseSpringAction(this, const cinfo*)
	inline constexpr std::uint64_t MOUSE_SPRING_APPLY_ID = 2278514;  // hknpBSMouseSpringAction::applyAction(world, dt)

	// The let-go wrapper's bytes: `cmp dword [rcx+0CE8h], 0; jne GRAB_END` (the jump's distance left out). `bodies letgo`
	// calls it only where the game has these bytes.
	inline constexpr std::array<std::uint8_t, 9> END_IF_HELD_BYTES{ 0x83, 0xB9, 0xE8, 0x0C, 0x00, 0x00, 0x00, 0x0F, 0x85 };

	inline bool EndIfHeldMatches(std::span<const std::uint8_t> a_bytes)
	{
		return a_bytes.size() >= END_IF_HELD_BYTES.size() && std::equal(END_IF_HELD_BYTES.begin(), END_IF_HELD_BYTES.end(), a_bytes.begin());
	}

	// The wrapper's bytes with the jump's distance (13 in all).
	inline constexpr std::size_t END_IF_HELD_LENGTH = END_IF_HELD_BYTES.size() + 4;

	// Where the wrapper's `jne` goes, read from its bytes at a_at: GRAB_END's address in 1.11.240. `bodies letgo` calls the
	// wrapper only when the bytes match and the jump lands on GRAB_END, so a wrapper of another build is never called.
	inline std::optional<std::uintptr_t> EndIfHeldTarget(std::span<const std::uint8_t> a_bytes, std::uintptr_t a_at)
	{
		if (a_bytes.size() < END_IF_HELD_LENGTH || !EndIfHeldMatches(a_bytes)) {
			return std::nullopt;
		}
		std::int32_t distance = 0;
		std::memcpy(&distance, a_bytes.data() + END_IF_HELD_BYTES.size(), sizeof(distance));
		return static_cast<std::uintptr_t>(static_cast<std::intptr_t>(a_at + END_IF_HELD_LENGTH) + distance);
	}

	// Whether a body's own place (Havok units, hknpBody::m_transform) is where a SetTransform meant to put it: a_meant in the
	// units the transform was read in (a_units). Mode a of `bodies move` sets one body, checks it so, and puts it back and moves
	// nothing more when the engine's SetTransform took other units than its GetTransform gave (a ragdoll 70 times as far away).
	inline bool PlacedAsMeant(const Vec3& a_body, const Vec3& a_meant, Units a_units, float a_bsToHk)
	{
		if (a_units == Units::kUnknown || !Finite(a_body) || !Finite(a_meant)) {
			return false;
		}
		const Vec3  want = a_units == Units::kHavok ? a_meant : Scale(a_meant, a_bsToHk);
		const float tolerance = 0.01f * std::max(1.0f, Length(want));
		return Length(Sub(a_body, want)) <= tolerance;
	}

	// The mouse spring's fields, read from its constructor (MOUSE_SPRING_CTOR_ID): the action's body id at +0x18, then the
	// cinfo's 0x90 bytes copied from +0x20 and five floats from +0xC0. `bodies grab` dumps SPRING_BYTES of a live one.
	inline constexpr std::size_t SPRING_BODY_OFFSET = 0x18;
	inline constexpr std::size_t SPRING_BYTES = 0xD4;
	inline constexpr std::size_t MOTION_BYTES = 0x80;  // an hknpMotion

	// ---- watching corpses knocked about (blasts, gunfire, bumps) ----

	// One corpse watched over a stretch of frames: how far it went and how fast, and when it started moving.
	class Track
	{
	public:
		void Sample(const Vec3& a_at, float a_seconds, float a_sinceStart)
		{
			if (!Finite(a_at)) {
				return;
			}
			if (!seen) {
				first = last = a_at;
				seen = true;
				return;
			}
			const float step = Length(Sub(a_at, last));
			if (a_seconds > 0.0f) {
				peak = std::max(peak, step / a_seconds);
			}
			path += step;
			if (!movedAt && Length(Sub(a_at, first)) > MOVED) {
				movedAt = a_sinceStart;
			}
			last = a_at;
		}

		[[nodiscard]] bool                 Seen() const { return seen; }
		[[nodiscard]] Vec3                 First() const { return first; }
		[[nodiscard]] Vec3                 Last() const { return last; }
		[[nodiscard]] float                Moved() const { return seen ? Length(Sub(last, first)) : 0.0f; }
		[[nodiscard]] float                Path() const { return path; }
		[[nodiscard]] float                Peak() const { return peak; }
		[[nodiscard]] std::optional<float> MovedAt() const { return movedAt; }

		static constexpr float MOVED = 4.0f;  // units from where it lay before it counts as moved

	private:
		Vec3                 first{}, last{};
		float                path = 0.0f, peak = 0.0f;
		std::optional<float> movedAt;
		bool                 seen = false;
	};
}
