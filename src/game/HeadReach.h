#pragma once

#include "game/ArmReach.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <span>

// A head brought to a place by the bones from the lower spine up, for two friends' mouths to meet over the game's hug (the
// game has no kiss). Laid over whatever the body does already, as ArmReach.h does for a hand, with its types and arithmetic.
// Free of the game, so it is tested; ArmPose.cpp reads and writes the bones, Kiss.cpp says when.
namespace HeadReach
{
	using ArmReach::Bone;
	using ArmReach::Cross;
	using ArmReach::Dot;
	using ArmReach::Finite;
	using ArmReach::Length;
	using ArmReach::Turn;
	using ArmReach::Under;
	using ArmReach::Vec;

	// The bones that bend, from the lowest up, each the next one's parent: the human skeleton's SPINE1, SPINE2, Chest, Neck and
	// HEAD. The one below them, COM, stays (CharacterAssets\skeleton.nif and skeleton.hkx have the same chain).
	inline constexpr std::size_t BONES = 5;
	inline constexpr std::size_t NECK = 3;
	inline constexpr std::size_t HEAD = 4;

	// The HEAD bone's own axes, read off that skeleton as it stands (its feet at 0, facing +y): x goes up, y ahead out of the
	// face, z to the head's left. The head's mesh says the same (BaseMaleHead.nif is weighted to HEAD, and its nose is along y).
	constexpr Vec UpOf(const Turn& a_head) { return a_head.row[0]; }
	constexpr Vec AheadOf(const Turn& a_head) { return a_head.row[1]; }
	// The head that looks along a_ahead with its crown along a_up (each of length 1, square to each other).
	constexpr Turn Looking(const Vec& a_ahead, const Vec& a_up) { return Turn{ { a_up, a_ahead, Cross(a_up, a_ahead) } }; }

	// What the rig tunes (the dev command `kiss`). Lengths in units, angles in degrees.
	struct Settings
	{
		// Where the lips meet, from the HEAD bone and along its axes. The game's head meshes, brought into that bone by their own
		// binding, have them 1.8 to 1.9 below it, and their fronts 8.1 to 8.2 (man) and 8.5 to 8.7 (woman) ahead.
		Vec mouth{ -1.85f, 8.4f, 0.0f };
		// Each head to its own right, so the two noses pass each other. They stick out 1.3 past the lips, 2.2 above them.
		// With the game's own heads they stop cutting into each other between 28 and 32.
		float tilt = 30.0f;
		// Between the lips; less than 0 presses them together. Filmed best: at 0 they only just touch, -1.2 cuts into the faces.
		float gap = -0.6f;
		float closer = 0.0f;  // how much nearer than in the hug the two stand
		// How far each bone may turn from where the animation has it. One that may turn more also takes more of the way. The neck
		// and the head need this much: the hug has the two look past each other, some 65 degrees off, and that turns them back.
		std::array<float, BONES> limits{ 6.0f, 8.0f, 12.0f, 50.0f, 60.0f };
		float eyes = 1.0f;  // how far shut (Eyelids.h)
	};

	// One of the numbers by its name, with how far it may go: nothing the rig types turns a head inside out.
	struct Number
	{
		const char*  name = nullptr;
		float*       value = nullptr;
		float        least = 0.0f;
		float        most = 0.0f;
	};
	inline std::array<Number, 12> Numbers(Settings& a_settings)
	{
		return { {
			{ "mouthup", &a_settings.mouth.x, -10.0f, 10.0f },
			{ "mouthahead", &a_settings.mouth.y, 0.0f, 20.0f },
			{ "mouthleft", &a_settings.mouth.z, -5.0f, 5.0f },
			{ "tilt", &a_settings.tilt, -60.0f, 60.0f },
			{ "gap", &a_settings.gap, -5.0f, 20.0f },
			{ "closer", &a_settings.closer, -20.0f, 20.0f },
			{ "spine1", &a_settings.limits[0], 0.0f, 90.0f },
			{ "spine2", &a_settings.limits[1], 0.0f, 90.0f },
			{ "chest", &a_settings.limits[2], 0.0f, 90.0f },
			{ "neck", &a_settings.limits[NECK], 0.0f, 90.0f },
			{ "head", &a_settings.limits[HEAD], 0.0f, 90.0f },
			{ "eyes", &a_settings.eyes, 0.0f, 1.0f },
		} };
	}

	constexpr float Radians(float a_degrees) { return a_degrees * std::numbers::pi_v<float> / 180.0f; }

	// ---- turns --------------------------------------------------------------------------------------------------------

	// a_turn turned about a_by, as far as that is long (radians).
	inline Turn Turned(const Turn& a_turn, const Vec& a_by)
	{
		const float angle = Length(a_by);
		if (!(angle > 1e-6f)) {
			return a_turn;
		}
		const auto  axis = a_by * (1.0f / angle);
		const float c = std::cos(angle);
		const float s = std::sin(angle);
		Turn        out;
		for (std::size_t i = 0; i < 3; ++i) {
			out.row[i] = ArmReach::Around(axis, c, s, a_turn.row[i]);
		}
		return out;
	}
	// What takes a_from to a_to that way, the short way round.
	inline Vec Between(const Turn& a_from, const Turn& a_to)
	{
		Vec   twice{};  // the axis, as long as twice the sine
		float sum = -1.0f;
		for (std::size_t i = 0; i < 3; ++i) {
			twice = twice + Cross(a_from.row[i], a_to.row[i]);
			sum += Dot(a_from.row[i], a_to.row[i]);
		}
		const float sine = Length(twice);
		const float angle = std::atan2(sine, sum);
		if (sine > 1e-3f) {
			return twice * (angle / sine);
		}
		if (sum > 0.0f) {
			return twice * 0.5f;
		}
		// Half a turn: the axis is what stays, so it lies in the middle of any row and where that row goes.
		Vec best{};
		for (std::size_t i = 0; i < 3; ++i) {
			if (const auto middle = a_from.row[i] + a_to.row[i]; Length(middle) > Length(best)) {
				best = middle;
			}
		}
		return best * (angle / Length(best));
	}

	// ---- the two together ----------------------------------------------------------------------------------------------

	// What one head is to do.
	struct Goal
	{
		Vec  mouth;  // in the world
		Turn head;
	};
	struct Meeting
	{
		Goal one;
		Goal other;
	};
	inline Vec MouthOf(const Bone& a_head, const Vec& a_mouth) { return a_head.place + Out(a_head.turn, a_mouth) * a_head.scale; }

	// Where the mouths of two heads meet, and how each head is held there: level, each looking at the other, tilted to its own
	// right. The place is the one both reach by moving the least, so it lies between the heads as their animation has them.
	// Told the other way round it is the same place, so both games find the same. Nothing if one head is over the other.
	inline std::optional<Meeting> Meet(const Bone& a_one, const Bone& a_other, const Settings& a_settings)
	{
		auto way = a_other.place - a_one.place;
		way.z = 0.0f;
		const float far = Length(way);
		if (!Finite(a_one.place) || !Finite(a_other.place) || !std::isfinite(far) || !(far > 1.0f)) {
			return std::nullopt;
		}
		way = way * (1.0f / far);
		const Vec   up{ 0.0f, 0.0f, 1.0f };
		const auto  right = Cross(way, up);  // of the one; the other's is the opposite
		const float c = std::cos(Radians(a_settings.tilt));
		const float s = std::sin(Radians(a_settings.tilt));
		const auto  one = Looking(way, up * c + right * s);
		const auto  other = Looking(way * -1.0f, up * c - right * s);
		const auto  middle = (MouthOf({ one, a_one.place, a_one.scale }, a_settings.mouth) + MouthOf({ other, a_other.place, a_other.scale }, a_settings.mouth)) * 0.5f;
		const auto  half = way * (a_settings.gap * 0.5f);
		if (!Finite(middle) || !Finite(half)) {
			return std::nullopt;
		}
		return Meeting{ { middle - half, one }, { middle + half, other } };
	}

	// ---- one body ------------------------------------------------------------------------------------------------------

	struct Posed
	{
		Bone  animated;     // the head as its animation has it, in the world
		Vec   mouth;        // where the mouth is now
		float off = 0.0f;   // from the goal, had it gone all the way
	};

	inline constexpr int   ROUNDS = 24;
	inline constexpr float THERE = 0.02f;  // units
	inline constexpr float STRIDE = 8.0f;  // units a round goes at most: the sums are for small turns

	// Turns the bones so that the mouth comes to the goal and the head is held as it says, or as near as the limits let it.
	// a_above: the lowest one's parent, in the world. a_bones: each in its parent's space. a_weight: how much of each bone's
	// turn is done, so 0 leaves them alone and what is between comes and goes softly. Nothing, with no bone changed, if it
	// can't be told.
	//
	// The neck takes its share of the head's turn first, the head the rest. Then all below the head bend a little each round
	// to bring the mouth nearer, the freer ones more (damped least squares over their turns), and the head is set right again.
	inline std::optional<Posed> Pose(const Bone& a_above, std::span<Bone> a_bones, const Goal& a_goal, const Settings& a_settings, float a_weight)
	{
		if (a_bones.size() != BONES || !Finite(a_goal.mouth) || !std::isfinite(a_weight)) {
			return std::nullopt;
		}
		std::array<Bone, BONES>  bones;  // as they are bent
		std::array<Bone, BONES>  world;
		std::array<float, BONES> limits;
		for (std::size_t i = 0; i < BONES; ++i) {
			bones[i] = a_bones[i];
			limits[i] = std::isfinite(a_settings.limits[i]) ? Radians(std::clamp(a_settings.limits[i], 0.0f, 120.0f)) : 0.0f;
		}
		const auto parent = [&](std::size_t a_index) -> const Bone& { return a_index == 0 ? a_above : world[a_index - 1]; };
		const auto place = [&](std::size_t a_from) {
			for (auto i = a_from; i < BONES; ++i) {
				world[i] = Under(parent(i), bones[i]);
			}
		};
		// The bone turned to a_to (in the world), as far as it may.
		const auto turn = [&](std::size_t a_index, const Turn& a_to) {
			auto        by = Between(a_bones[a_index].turn, LocalTurn(parent(a_index).turn, a_to));
			const float angle = Length(by);
			if (angle > limits[a_index]) {
				by = by * (limits[a_index] / angle);
			}
			bones[a_index].turn = Turned(a_bones[a_index].turn, by);
		};

		place(0);
		Posed out{ .animated = world[HEAD] };
		if (const float both = limits[NECK] + limits[HEAD]; both > 0.0f) {
			turn(NECK, Turned(world[NECK].turn, Between(world[HEAD].turn, a_goal.head) * (limits[NECK] / both)));
			place(NECK);
		}
		for (int round = 0;; ++round) {
			turn(HEAD, a_goal.head);
			place(HEAD);
			const auto mouth = MouthOf(world[HEAD], a_settings.mouth);
			auto       way = a_goal.mouth - mouth;
			out.off = Length(way);
			if (!(out.off > THERE) || round == ROUNDS) {
				break;
			}
			way = way * std::min(1.0f, STRIDE / out.off);
			// The way as a sum of what each bone's turn does: bone i turned by weight * (arm x y), with y from this 3 by 3.
			std::array<Vec, 3> sum{};
			for (std::size_t i = 0; i < HEAD; ++i) {
				const auto  arm = mouth - world[i].place;
				const float freed = limits[i] * limits[i];
				const float square = Dot(arm, arm);
				sum[0] = sum[0] + (Vec{ square, 0, 0 } - arm * arm.x) * freed;
				sum[1] = sum[1] + (Vec{ 0, square, 0 } - arm * arm.y) * freed;
				sum[2] = sum[2] + (Vec{ 0, 0, square } - arm * arm.z) * freed;
			}
			const float damp = 0.01f * (sum[0].x + sum[1].y + sum[2].z);
			sum[0].x += damp;
			sum[1].y += damp;
			sum[2].z += damp;
			const float whole = Dot(sum[0], Cross(sum[1], sum[2]));
			if (!(whole > 1e-9f)) {
				break;  // nothing below the head may turn
			}
			const auto y = (Cross(sum[1], sum[2]) * way.x + Cross(sum[2], sum[0]) * way.y + Cross(sum[0], sum[1]) * way.z) * (1.0f / whole);
			std::array<Turn, HEAD> to;
			for (std::size_t i = 0; i < HEAD; ++i) {
				to[i] = Turned(world[i].turn, Cross(mouth - world[i].place, y) * (limits[i] * limits[i]));
			}
			for (std::size_t i = 0; i < HEAD; ++i) {
				turn(i, to[i]);
			}
			place(0);
		}
		// Part of the way: that part of each bone's turn.
		const float weight = std::clamp(a_weight, 0.0f, 1.0f);
		for (std::size_t i = 0; i < BONES; ++i) {
			bones[i].turn = Turned(a_bones[i].turn, Between(a_bones[i].turn, bones[i].turn) * weight);
		}
		place(0);
		out.mouth = MouthOf(world[HEAD], a_settings.mouth);
		bool whole = Finite(out.mouth) && std::isfinite(out.off);
		for (const auto& bone : bones) {
			whole = whole && Finite(bone.turn.row[0]) && Finite(bone.turn.row[1]) && Finite(bone.turn.row[2]);
		}
		if (!whole) {
			return std::nullopt;
		}
		std::ranges::copy(bones, a_bones.begin());
		return out;
	}

	// ---- when --------------------------------------------------------------------------------------------------------------

	inline constexpr float SETTLES = 1.5f;  // seconds a hug has gone on before the heads move: its file is loaded and blended in
	inline constexpr float COMES = 0.9f;    // seconds until the mouths are there
	inline constexpr float GOES = 0.8f;     // and until the heads are the animation's again, over the body standing up from the hug

	// How far into the kiss the two are. It goes on from where it is, so one let go of on its way in doesn't jump.
	class Ease
	{
	public:
		void Step(bool a_on, float a_seconds)
		{
			const float by = std::isfinite(a_seconds) ? std::max(0.0f, a_seconds) : 0.0f;
			part = std::clamp(part + (a_on ? by / COMES : -by / GOES), 0.0f, 1.0f);
		}
		void                Clear() { part = 0.0f; }
		[[nodiscard]] bool  Any() const { return part > 0.0f; }
		[[nodiscard]] float Weight() const { return part * part * (3.0f - 2.0f * part); }

	private:
		float part = 0.0f;
	};
}
