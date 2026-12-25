#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>

// An arm turned at the shoulder and the elbow so that its hand comes to a place, for two friends' hands to meet (a
// high-five, holding hands: the game has no animation for either). Laid over whatever the arm does already. Kept free of
// the game so it can be tested; ArmPose.cpp reads and writes the bones.
namespace ArmReach
{
	struct Vec
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;

		friend constexpr Vec operator+(const Vec& a, const Vec& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
		friend constexpr Vec operator-(const Vec& a, const Vec& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
		friend constexpr Vec operator*(const Vec& a, float b) { return { a.x * b, a.y * b, a.z * b }; }
	};
	constexpr float Dot(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
	constexpr Vec   Cross(const Vec& a, const Vec& b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
	inline float    Length(const Vec& a) { return std::sqrt(Dot(a, a)); }
	inline bool     Finite(const Vec& a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

	// A bone's turn as the engine keeps it: the rows are the bone's own axes in the space of its parent (or the world). So a
	// place of the bone's is x * row 0 + y * row 1 + z * row 2 there, as +13998F0 (ID 2258070) writes a pose's quaternions.
	struct Turn
	{
		std::array<Vec, 3> row{ Vec{ 1, 0, 0 }, Vec{ 0, 1, 0 }, Vec{ 0, 0, 1 } };
	};
	constexpr Vec Out(const Turn& a_turn, const Vec& a) { return a_turn.row[0] * a.x + a_turn.row[1] * a.y + a_turn.row[2] * a.z; }
	constexpr Vec In(const Turn& a_turn, const Vec& a) { return { Dot(a_turn.row[0], a), Dot(a_turn.row[1], a), Dot(a_turn.row[2], a) }; }

	struct Bone
	{
		Turn  turn;
		Vec   place;
		float scale = 1.0f;
	};
	// A bone in the space its parent is in, and back.
	constexpr Bone Under(const Bone& a_parent, const Bone& a_local)
	{
		Bone out{ {}, a_parent.place + Out(a_parent.turn, a_local.place) * a_parent.scale, a_parent.scale * a_local.scale };
		for (std::size_t i = 0; i < 3; ++i) {
			out.turn.row[i] = Out(a_parent.turn, a_local.turn.row[i]);
		}
		return out;
	}
	constexpr Turn LocalTurn(const Turn& a_parent, const Turn& a_world)
	{
		Turn out;
		for (std::size_t i = 0; i < 3; ++i) {
			out.row[i] = In(a_parent, a_world.row[i]);
		}
		return out;
	}

	// a turned about the axis (of length 1) by the angle whose cosine and sine these are.
	constexpr Vec Around(const Vec& a_axis, float a_cosine, float a_sine, const Vec& a)
	{
		return a * a_cosine + Cross(a_axis, a) * a_sine + a_axis * (Dot(a_axis, a) * (1.0f - a_cosine));
	}
	// a_turn turned the shortest way that takes the direction a_from to a_to (both of length 1).
	inline Turn Swung(const Turn& a_turn, const Vec& a_from, const Vec& a_to)
	{
		auto        axis = Cross(a_from, a_to);
		const float sine = Length(axis);
		const float cosine = Dot(a_from, a_to);
		if (sine < 1e-5f) {
			if (cosine > 0.0f) {
				return a_turn;
			}
			axis = Cross(a_from, std::abs(a_from.z) < 0.9f ? Vec{ 0, 0, 1 } : Vec{ 1, 0, 0 });  // straight back: about any axis across it
			axis = axis * (1.0f / Length(axis));
		} else {
			axis = axis * (1.0f / sine);
		}
		Turn out;
		for (std::size_t i = 0; i < 3; ++i) {
			out.row[i] = Around(axis, cosine, sine, a_turn.row[i]);
		}
		return out;
	}

	// An arm is never quite straight nor folded shut: the elbow would flip from one frame to the next.
	inline constexpr float STRAIGHTEST = 0.995f;
	inline constexpr float SHORTEST = 1.05f;

	// Where the elbow goes for the hand to be at a_target, or as near to it as the arm reaches, and where the hand is then.
	// It bends the way it does now; one that is straight bends downward.
	struct Reached
	{
		Vec elbow;
		Vec hand;
	};
	inline std::optional<Reached> Reach(const Vec& a_shoulder, const Vec& a_elbow, const Vec& a_hand, const Vec& a_target)
	{
		const float upper = Length(a_elbow - a_shoulder);
		const float lower = Length(a_hand - a_elbow);
		const auto  way = a_target - a_shoulder;
		const float far = Length(way);
		if (!Finite(a_shoulder) || !Finite(a_elbow) || !Finite(a_hand) || !Finite(a_target) || !(upper > 1.0f) || !(lower > 1.0f) || !(far > 0.01f) || !std::isfinite(far)) {
			return std::nullopt;
		}
		const auto  ahead = way * (1.0f / far);
		const float most = (upper + lower) * STRAIGHTEST;
		const float reach = std::clamp(far, std::min(std::abs(upper - lower) * SHORTEST + 0.5f, most), most);

		auto bend = (a_elbow - a_shoulder) - ahead * Dot(a_elbow - a_shoulder, ahead);
		if (Length(bend) < 0.05f * upper) {
			const Vec down{ 0, 0, -1 };
			bend = down - ahead * Dot(down, ahead);
			if (Length(bend) < 0.05f) {
				bend = Vec{ 1, 0, 0 } - ahead * ahead.x;  // the arm hangs or points straight up
			}
		}
		bend = bend * (1.0f / Length(bend));

		const float along = (upper * upper - lower * lower + reach * reach) / (2.0f * reach);
		const float aside = std::sqrt(std::max(0.0f, upper * upper - along * along));
		return Reached{ a_shoulder + ahead * along + bend * aside, a_shoulder + ahead * reach };
	}

	// A place on the way from where the arm's own animation has its hand (0) to a_target (1), so that a pose comes and goes softly.
	// The bones as Pose takes them.
	inline Vec PartWay(const Bone& a_above, std::span<const Bone> a_arm, const Vec& a_target, float a_weight)
	{
		if (a_weight >= 1.0f) {
			return a_target;
		}
		auto hand = a_above;
		for (const auto& bone : a_arm) {
			hand = Under(hand, bone);
		}
		return hand.place + (a_target - hand.place) * a_weight;
	}

	// The arm's bones from the upper arm to the hand, each in its parent's space, below a_above (the upper arm's parent, in
	// the world). a_elbow: which of them the elbow is at (the first forearm bone). Turns the upper arm and that one, so that
	// the hand is at a_target or as near as it gets; the wrist and what is between keep their own turns. Says where the hand
	// is then, or nothing, with no bone changed, if it can't be told.
	inline std::optional<Vec> Pose(const Bone& a_above, std::span<Bone> a_arm, std::size_t a_elbow, const Vec& a_target)
	{
		if (a_arm.size() < 3 || a_elbow == 0 || a_elbow + 1 >= a_arm.size()) {
			return std::nullopt;
		}
		const auto upTo = [&](std::size_t a_last, Bone a_from, std::size_t a_first) {
			for (auto i = a_first; i <= a_last; ++i) {
				a_from = Under(a_from, a_arm[i]);
			}
			return a_from;
		};
		const auto upper = upTo(0, a_above, 0);
		const auto elbow = upTo(a_elbow, upper, 1);
		const auto hand = upTo(a_arm.size() - 1, elbow, a_elbow + 1);
		const auto reached = Reach(upper.place, elbow.place, hand.place, a_target);
		if (!reached) {
			return std::nullopt;
		}
		const auto toward = [](const Vec& a_from, const Vec& a_to) {
			const auto way = a_to - a_from;
			return way * (1.0f / Length(way));
		};
		const auto before = a_arm[0];
		const auto shoulder = Swung(upper.turn, toward(upper.place, elbow.place), toward(upper.place, reached->elbow));
		a_arm[0].turn = LocalTurn(a_above.turn, shoulder);
		// The elbow with the shoulder turned, then turned itself.
		const auto held = upTo(a_elbow - 1, upTo(0, a_above, 0), 1);
		const auto bent = Under(held, a_arm[a_elbow]);
		const auto reaching = upTo(a_arm.size() - 1, bent, a_elbow + 1);
		const auto forearm = Swung(bent.turn, toward(bent.place, reaching.place), toward(bent.place, reached->hand));
		const auto was = a_arm[a_elbow].turn;
		a_arm[a_elbow].turn = LocalTurn(held.turn, forearm);
		const auto at = upTo(a_arm.size() - 1, a_above, 0).place;
		if (!Finite(at)) {
			a_arm[0] = before;
			a_arm[a_elbow].turn = was;
			return std::nullopt;
		}
		return at;
	}
}
