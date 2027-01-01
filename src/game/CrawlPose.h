#pragma once

#include "game/ArmReach.h"
#include "game/CrawlClip.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <numbers>
#include <optional>
#include <span>
#include <string>

namespace RE
{
	class Actor;
}

// A downed player who crawls (bDownedCrawl) is seen crawling, in their own game and in their friends'. The game has no human
// crawl, and its behavior graph takes no animation file of ours while it lies in its downed state (docs/DESIGN.md), so the
// crawl is laid over the downed pose bone by bone after the graph's step, as ArmPose lays an arm. The graph is told
// nothing, so its downed pose and its get-up play as ever underneath.
//
// First what is free of the game and tested: when the crawl shows and how far through it is (Motion), and the pose (Lay). Then
// the part that reads and writes the bones (CrawlPose.cpp).
namespace CrawlPose
{
	using ArmReach::Bone;
	using ArmReach::Turn;
	using ArmReach::Vec;

	// The bones it turns, parents first.
	enum Index : std::size_t
	{
		kCom,
		kPelvis,
		kSpine1,
		kSpine2,
		kChest,
		kNeck,
		kHead,
		kLeftCollar,
		kLeftUpperArm,
		kLeftForeArm1,
		kLeftForeArm2,
		kLeftForeArm3,
		kLeftHand,
		kRightCollar,
		kRightUpperArm,
		kRightForeArm1,
		kRightForeArm2,
		kRightForeArm3,
		kRightHand,
		kLeftThigh,
		kLeftCalf,
		kLeftFoot,
		kRightThigh,
		kRightCalf,
		kRightFoot,
		kBones,
	};

	struct Joint
	{
		const char* name;
		std::size_t parent;  // kBones: the actor's root
		std::size_t part;    // its turn in CrawlClip's table; PARTS: the forearm's lower bones, which share the hand's twist
	};
	inline constexpr std::array<Joint, kBones> JOINTS{ {
		{ "COM", kBones, 0 },
		{ "Pelvis", kCom, 0 },
		{ "Spine1", kCom, 1 },
		{ "Spine2", kSpine1, 2 },
		{ "Chest", kSpine2, 3 },
		{ "Neck", kChest, 4 },
		{ "Head", kNeck, 5 },
		{ "LArm_Collarbone", kChest, 6 },
		{ "LArm_UpperArm", kLeftCollar, 7 },
		{ "LArm_ForeArm1", kLeftUpperArm, 8 },
		{ "LArm_ForeArm2", kLeftForeArm1, CrawlClip::PARTS },
		{ "LArm_ForeArm3", kLeftForeArm2, CrawlClip::PARTS },
		{ "LArm_Hand", kLeftForeArm3, 9 },
		{ "RArm_Collarbone", kChest, 10 },
		{ "RArm_UpperArm", kRightCollar, 11 },
		{ "RArm_ForeArm1", kRightUpperArm, 12 },
		{ "RArm_ForeArm2", kRightForeArm1, CrawlClip::PARTS },
		{ "RArm_ForeArm3", kRightForeArm2, CrawlClip::PARTS },
		{ "RArm_Hand", kRightForeArm3, 13 },
		{ "LLeg_Thigh", kPelvis, 14 },
		{ "LLeg_Calf", kLeftThigh, 15 },
		{ "LLeg_Foot", kLeftCalf, 16 },
		{ "RLeg_Thigh", kPelvis, 17 },
		{ "RLeg_Calf", kRightThigh, 18 },
		{ "RLeg_Foot", kRightCalf, 19 },
	} };

	// How far the body goes in one round of the crawl, in game units: what a hand or a knee on the ground goes back under
	// the body, as the clip is made. The crawl goes on by the way made, not by time, so that what lies on the ground stays
	// where it is.
	inline constexpr float STRIDE = CrawlClip::STRIDE;
	inline constexpr float TURN_REACH = 20.0f;     // units of crawl for a turn on the spot by a radian
	inline constexpr float STARTS_AT = 6.0f;       // units a second: slower is lying still (a stand-in settling into its place)
	inline constexpr float STARTS_AFTER = 3.0f;    // units made on end before the body goes over into the crawl
	inline constexpr float CARRIED = 120.0f;       // faster (DownRules::CRAWL_SPEED is 40): an elevator, a new start, a friend's catching up
	// Seconds of way their speed is told by. Never by one step: a place moves on by the clock, and the animation's step is as long as
	// the frame before, so on uneven frames one step's way over its own time is several times the speed. It is also how long
	// they move before the crawl begins, or somebody carried would begin it before they are found to be.
	inline constexpr float WINDOW = 0.12f;
	// Seconds down before a crawl shows. The game's fall into its downed pose carries the body some 30 units over about three
	// seconds (told from a game's log), which by the place alone looks like a crawl.
	inline constexpr float FALLS = 3.5f;
	inline constexpr float UNSEEN = 1.0f;          // seconds between two steps from which the way between them is no crawl
	inline constexpr float STAYS = 2.0f;           // seconds still before they turn back into the game's downed pose
	inline constexpr float DOWN_INTO = 0.6f;       // seconds from the downed pose into the crawl
	inline constexpr float BACK = 0.8f;            // ... and back into it
	inline constexpr float LET_GO = 0.25f;         // ... and out of it when they get up, are knocked over or die: the game's own comes through
	inline constexpr float LONGEST_STEP = 0.1f;    // seconds: a hitch counts as this much

	// Whether the fall into the downed pose is over, by the animation's own steps.
	class Fall
	{
	public:
		// a_down: down and not knocked over; otherwise the next fall counts from its start.
		bool Over(bool a_down, float a_seconds)
		{
			if (!a_down) {
				lain = 0.0f;
			} else if (a_seconds > 0.0f) {
				lain = std::min(lain + std::min(a_seconds, LONGEST_STEP), FALLS);
			}
			return lain >= FALLS;
		}

	private:
		float lain = 0.0f;  // seconds
	};

	// One actor's crawl, from where they are as their animation steps. Our own player and a friend's stand-in alike, so nothing
	// about it is sent.
	class Motion
	{
	public:
		struct Seen
		{
			bool  may = false;  // down, not knocked over, and allowed (Allow)
			float x = 0.0f;
			float y = 0.0f;
			float heading = 0.0f;  // radians, clockwise from north
			double at = 0.0;       // seconds on the clock their place goes by, not the animation's
		};

		void Step(const Seen& a_seen, float a_seconds)
		{
			if (!(a_seconds > 0.0f) || !std::isfinite(a_seen.x) || !std::isfinite(a_seen.y) || !std::isfinite(a_seen.heading)) {
				return;  // the game stands still
			}
			const float ran = std::min(a_seconds, LONGEST_STEP);
			float       ahead = 0.0f;
			Stride      made;
			if (last) {
				const float x = a_seen.x - last->x;
				const float y = a_seen.y - last->y;
				made.took = static_cast<float>(a_seen.at - last->at);
				made.way = std::hypot(x, y);
				made.turned = std::fabs(std::remainder(a_seen.heading - last->heading, 2.0f * std::numbers::pi_v<float>)) * TURN_REACH;
				ahead = x * std::sin(a_seen.heading) + y * std::cos(a_seen.heading) < 0.0f ? -1.0f : 1.0f;
				if (made.took >= 0.0f && made.took <= UNSEEN) {
					lately.push_back(made);
				} else {
					made = {};
					lately.clear();
				}
			}
			last = a_seen;
			Stride all;
			for (const auto& one : lately) {
				all.took += one.took;
				all.way += one.way;
				all.turned += one.turned;
			}
			// Two at the least: after a hitch, a place a frame late has its way in the short step beside the long one.
			while (lately.size() > 2 && all.took - lately.front().took >= WINDOW) {
				all.took -= lately.front().took;
				all.way -= lately.front().way;
				all.turned -= lately.front().turned;
				lately.pop_front();
			}
			const float over = std::max(all.took, WINDOW);
			if (all.way > CARRIED * over) {
				made = all = {};
			}
			speed = (all.way + all.turned) / over;
			if (a_seen.may && speed >= STARTS_AT) {
				on += made.way + made.turned;
				moving += made.took;
				still = 0.0f;
			} else {
				on = 0.0f;
				moving = 0.0f;
				still += ran;
			}
			const bool shows = a_seen.may && ((on >= STARTS_AFTER && moving >= WINDOW) || (weight > 0.0f && still < STAYS));
			weight = shows ? std::min(1.0f, weight + ran / DOWN_INTO) : std::max(0.0f, weight - ran / (a_seen.may ? BACK : LET_GO));
			if (a_seen.may) {
				phase += ahead * (made.way + made.turned) / STRIDE;
				phase -= std::floor(phase);
			}
		}

		// The crawl is gone at once, not over LET_GO: they died, were knocked over, or the game was loaded.
		void End() { weight = on = moving = 0.0f; }

		// How much of the crawl shows: 0, the game's own pose, to 1.
		[[nodiscard]] float Weight() const { return weight * weight * (3.0f - 2.0f * weight); }
		[[nodiscard]] float Phase() const { return phase; }  // 0 to 1, how far through a round
		[[nodiscard]] float Speed() const { return speed; }

	private:
		struct Stride
		{
			float took = 0.0f;  // seconds, by Seen::at
			float way = 0.0f;
			float turned = 0.0f;  // in units
		};

		std::optional<Seen> last;
		std::deque<Stride>  lately;          // the steps of the last WINDOW
		float               moving = 0.0f;   // seconds, as `on` is units
		float               speed = 0.0f;   // units a second
		float               on = 0.0f;      // units made without lying still
		float               still = 0.0f;   // seconds
		float               weight = 0.0f;  // before it is eased
		float               phase = 0.0f;
	};

	struct Quat
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
		float w = 1.0f;
	};
	inline Turn TurnOf(const Quat& a)
	{
		return { { Vec{ 1 - 2 * (a.y * a.y + a.z * a.z), 2 * (a.x * a.y + a.z * a.w), 2 * (a.x * a.z - a.y * a.w) },
			Vec{ 2 * (a.x * a.y - a.z * a.w), 1 - 2 * (a.x * a.x + a.z * a.z), 2 * (a.y * a.z + a.x * a.w) },
			Vec{ 2 * (a.x * a.z + a.y * a.w), 2 * (a.y * a.z - a.x * a.w), 1 - 2 * (a.x * a.x + a.y * a.y) } } };
	}
	inline Quat QuatOf(const Turn& a)
	{
		const auto& [x, y, z] = a.row;
		// Each part's size, the largest first, and the others' signs by it.
		const std::array<float, 4> size{ 1 + x.x - y.y - z.z, 1 - x.x + y.y - z.z, 1 - x.x - y.y + z.z, 1 + x.x + y.y + z.z };
		const auto                 most = std::ranges::max_element(size) - size.begin();
		const float                r = std::sqrt(std::max(size[most], 1e-12f));
		const float                h = 0.5f / r;
		switch (most) {
		case 0:
			return { 0.5f * r, (x.y + y.x) * h, (x.z + z.x) * h, (y.z - z.y) * h };
		case 1:
			return { (x.y + y.x) * h, 0.5f * r, (y.z + z.y) * h, (z.x - x.z) * h };
		case 2:
			return { (x.z + z.x) * h, (y.z + z.y) * h, 0.5f * r, (x.y - y.x) * h };
		default:
			return { (y.z - z.y) * h, (z.x - x.z) * h, (x.y - y.x) * h, 0.5f * r };
		}
	}
	// From one to the other the short way, at an even pace.
	inline Quat Between(const Quat& a, Quat b, float a_part)
	{
		float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
		if (dot < 0.0f) {
			b = { -b.x, -b.y, -b.z, -b.w };
			dot = -dot;
		}
		float from = 1.0f - a_part;
		float to = a_part;
		if (dot < 0.9995f) {
			const float angle = std::acos(dot);
			from = std::sin(from * angle) / std::sin(angle);
			to = std::sin(to * angle) / std::sin(angle);
		}
		const Quat  out{ a.x * from + b.x * to, a.y * from + b.y * to, a.z * from + b.z * to, a.w * from + b.w * to };
		const float length = std::sqrt(out.x * out.x + out.y * out.y + out.z * out.z + out.w * out.w);
		return { out.x / length, out.y / length, out.z / length, out.w / length };
	}
	// a turn about the bone's own length, below the bone it is in.
	inline Turn Twisted(float a_angle) { return TurnOf({ std::sin(a_angle * 0.5f), 0.0f, 0.0f, std::cos(a_angle * 0.5f) }); }

	// The clip's hips (in leg lengths), turns and wrists (in game units; the left one first) at a_phase, each in the space of
	// the actor, who looks along +Y with +Z up and is at the ground's height.
	struct Key
	{
		Vec                                hips;
		std::array<Turn, CrawlClip::PARTS> turns;
		std::array<Vec, 2>                 wrists;
	};
	inline Key KeyAt(float a_phase)
	{
		const float at = (a_phase - std::floor(a_phase)) * CrawlClip::KEYS;
		const auto  first = static_cast<std::size_t>(at) % CrawlClip::KEYS;
		const auto& a = CrawlClip::TABLE[first];
		const auto& b = CrawlClip::TABLE[(first + 1) % CrawlClip::KEYS];
		const float part = at - std::floor(at);
		const auto  value = [&](std::size_t a_i) { return (a[a_i] + (b[a_i] - a[a_i]) * part) * 1e-4f; };
		const auto  quat = [](const auto& a_row, std::size_t a_i) { return Quat{ a_row[a_i] * 1e-4f, a_row[a_i + 1] * 1e-4f, a_row[a_i + 2] * 1e-4f, a_row[a_i + 3] * 1e-4f }; };
		Key         out;
		out.hips = { value(0), value(1), value(2) };
		for (std::size_t i = 0; i < CrawlClip::PARTS; ++i) {
			out.turns[i] = TurnOf(Between(quat(a, 3 + i * 4), quat(b, 3 + i * 4), part));
		}
		for (std::size_t i = 0; i < out.wrists.size(); ++i) {
			const auto column = 3 + CrawlClip::PARTS * 4 + i * 3;
			out.wrists[i] = Vec{ value(column), value(column + 1), value(column + 2) } * 100.0f;
		}
		return out;
	}

	using Bones = std::array<Bone, kBones>;  // each below its parent

	// Each bone in the space of the actor.
	inline Bones InActor(const Bones& a_bones)
	{
		Bones out;
		for (std::size_t i = 0; i < kBones; ++i) {
			out[i] = JOINTS[i].parent == kBones ? a_bones[i] : ArmReach::Under(out[JOINTS[i].parent], a_bones[i]);
		}
		return out;
	}

	// A joint is no lower than this over the ground they lie on, once the crawl shows in full.
	inline constexpr float LOWEST = 3.0f;
	// On the way into the crawl and out of it, the end of each limb's bone is no lower than this: the joint there, or where
	// the fingers and the toes end, which are none of these bones. Under what the clip itself has them at, so that the
	// crawl in full is left as it is.
	inline constexpr float ELBOW_OVER = 3.0f;
	inline constexpr float WRIST_OVER = CrawlClip::WRIST - 0.1f;
	inline constexpr float FINGERS_OVER = 5.0f;  // bent, they reach down from the hand
	inline constexpr float KNEE_OVER = CrawlClip::KNEE - 0.1f;
	inline constexpr float ANKLE_OVER = CrawlClip::ANKLE - 0.1f;
	inline constexpr float TOES_OVER = 3.0f;
	inline constexpr float HAND_LONG = 15.0f;  // from the wrist to the fingers' ends, about
	inline constexpr float FOOT_LONG = 16.0f;  // ... and from the ankle to the toes'
	inline constexpr float NOD = 0.15f;        // radians the back nods at most, twice, for the hands to be on the ground
	inline constexpr float SWINGS = 3.0f;      // a wrist this far over where it lies is in the air

	// The crawl at a_phase over the pose the game has them in, a_weight of it (1: all). The bones keep their lengths, so that
	// only the hips' place changes. The clip is made for a skeleton of its own; on this one the knee that lies is put on the
	// ground, and the hands where the clip has them.
	// The downed pose sits with its legs ahead and the crawl has them under the hips: straight from one to the other they would
	// stand up on the way, so the legs go round by the sides, and no end of a limb goes under the ground.
	// False, and nothing changed, when it can't be told.
	inline bool Lay(Bones& a_bones, float a_phase, float a_weight)
	{
		const float leg = ArmReach::Length(a_bones[kLeftCalf].place) + ArmReach::Length(a_bones[kLeftFoot].place);
		if (!(a_weight > 0.0f) || !(leg > 1.0f) || !std::isfinite(leg) || !std::isfinite(a_phase)) {
			return false;
		}
		const auto key = KeyAt(a_phase);
		const auto turnOf = [&](std::size_t a_bone) -> const Turn& { return key.turns[JOINTS[a_bone].part]; };
		Bones      crawl = a_bones;
		crawl[kCom].place = key.hips * leg;
		for (std::size_t i = 0; i < kBones; ++i) {
			if (JOINTS[i].part == CrawlClip::PARTS) {
				crawl[i].turn = {};  // the forearm's lower bones, until the hand's twist is known
			} else if (i != kLeftHand && i != kRightHand) {
				crawl[i].turn = JOINTS[i].parent == kBones ? turnOf(i) : ArmReach::LocalTurn(turnOf(JOINTS[i].parent), turnOf(i));
			}
		}
		// On this skeleton's own lengths. One knee lies in every key: it is as high as the clip has it. Then the back nods
		// until the arms whose hands lie are as much bent as the clip has them, and each arm bends until its wrist is where
		// the clip has it, so that a hand on the ground neither floats, sinks nor slides whatever the arms' length.
		const auto length = [&](std::size_t a_bone) { return ArmReach::Length(a_bones[a_bone].place); };
		auto       there = InActor(crawl);
		crawl[kCom].place.z += CrawlClip::KNEE - std::min(there[kLeftCalf].place.z, there[kRightCalf].place.z);
		for (int i = 0; i < 2; ++i) {
			there = InActor(crawl);
			float nod = 0.0f;
			float shares = 0.0f;
			for (const auto wrist : { kLeftHand, kRightHand }) {
				const auto& to = key.wrists[wrist == kLeftHand ? 0 : 1];
				const float share = std::clamp(1.0f - (to.z - CrawlClip::WRIST) / SWINGS, 0.0f, 1.0f);  // a hand in the air has no say
				const float want = ArmReach::Length(turnOf(wrist - 4).row[0] * length(wrist - 3) + turnOf(wrist - 3).row[0] * (length(wrist - 2) + length(wrist - 1) + length(wrist)));
				const auto  way = to - there[wrist - 4].place;
				const float far = ArmReach::Length(way);
				const float ahead = there[wrist - 4].place.y - there[kSpine1].place.y;
				if (share > 0.0f && ahead > 10.0f && way.z < -10.0f) {
					nod += share * (want - far) * far / (-way.z * ahead);  // the shoulder goes up by the nod times `ahead`
					shares += share;
				}
			}
			if (!(shares > 0.0f) || !std::isfinite(nod)) {
				break;
			}
			nod = std::clamp(nod / shares, -NOD, NOD);
			Turn nodded;
			for (std::size_t row = 0; row < 3; ++row) {
				nodded.row[row] = ArmReach::Around({ 1, 0, 0 }, std::cos(nod), std::sin(nod), there[kSpine1].turn.row[row]);
			}
			crawl[kSpine1].turn = ArmReach::LocalTurn(there[kCom].turn, nodded);
		}
		for (const auto wrist : { kLeftHand, kRightHand }) {
			(void)ArmReach::Pose(InActor(crawl)[wrist - 5], std::span<Bone>(&crawl[wrist - 4], 5), 1, key.wrists[wrist == kLeftHand ? 0 : 1]);
		}
		there = InActor(crawl);
		// The hand's turn about the forearm's length, but for the quarter it always has there, is spread over the forearm, or the
		// skin at the wrist is wrung.
		for (const auto wrist : { kLeftHand, kRightHand }) {
			const auto  below = ArmReach::LocalTurn(there[wrist - 3].turn, turnOf(wrist));
			const auto  quat = QuatOf(below);
			const float quarter = std::numbers::pi_v<float> * (wrist == kLeftHand ? -0.5f : 0.5f);
			const float third = std::remainder(2.0f * std::atan2(quat.x, quat.w) - quarter, 2.0f * std::numbers::pi_v<float>) / 3.0f;
			crawl[wrist - 2].turn = crawl[wrist - 1].turn = Twisted(third);
			crawl[wrist].turn = ArmReach::LocalTurn(Twisted(2.0f * third), below);
		}
		// Half way, the knees are out to the sides and a little down, and bent, with the shins back along the ground.
		constexpr Turn LEFT{ { Vec{ -0.8192f, 0, -0.5736f }, Vec{ 0, 1, 0 }, Vec{ 0.5736f, 0, -0.8192f } } };
		constexpr Turn RIGHT{ { Vec{ 0.8192f, 0, -0.5736f }, Vec{ 0, 1, 0 }, Vec{ 0.5736f, 0, 0.8192f } } };
		constexpr Turn BENT{ { Vec{ 0, -1, 0 }, Vec{ 1, 0, 0 }, Vec{ 0, 0, 1 } } };
		const float    weight = std::min(a_weight, 1.0f);
		const auto     by = [&](const Turn& a, const Turn& a_half, const Turn& b) {
			const auto half = QuatOf(a_half);
			return TurnOf(Between(Between(QuatOf(a), half, weight), Between(half, QuatOf(b), weight), weight));
		};
		// The body bends down and the hips rise ahead of the legs, so that the head stays low and the knees come under them.
		const float bent = weight * (2.0f - weight);
		Bones out = a_bones;
		for (std::size_t i = 0; i < kBones; ++i) {
			out[i].turn = TurnOf(Between(QuatOf(a_bones[i].turn), QuatOf(crawl[i].turn), bent));
		}
		out[kCom].place = a_bones[kCom].place + (crawl[kCom].place - a_bones[kCom].place) * weight;
		out[kCom].place.z = a_bones[kCom].place.z + (crawl[kCom].place.z - a_bones[kCom].place.z) * bent;
		// The thighs by where they point for the actor, not for the hips, which turn over meanwhile.
		const auto  from = InActor(a_bones);
		const Turn  hips = InActor(out)[kPelvis].turn;
		for (const auto thigh : { kLeftThigh, kRightThigh }) {
			out[thigh].turn = ArmReach::LocalTurn(hips, by(from[thigh].turn, thigh == kLeftThigh ? LEFT : RIGHT, turnOf(thigh)));
			out[thigh + 1].turn = by(a_bones[thigh + 1].turn, BENT, crawl[thigh + 1].turn);
		}
		// No end of a limb's bone goes under the ground on the way, whatever the pose they come from: one that would is turned
		// up to it, the bones nearer the body first. Where the game's own pose has it lower, it rises from there.
		const auto keep = [&](std::size_t a_bone, float a_length, float a_least) {
			if (!(a_length > 0.01f)) {
				return;
			}
			const auto  now = InActor(out);
			const auto& along = now[a_bone].turn.row[0];
			const float was = std::min(a_least, from[a_bone].place.z + from[a_bone].turn.row[0].z * a_length);
			const float up = std::min(1.0f, (was + (a_least - was) * bent - now[a_bone].place.z) / a_length);
			if (!(along.z < up)) {
				return;
			}
			Vec         flat{ along.x, along.y, 0.0f };
			const float size = ArmReach::Length(flat);
			flat = size > 1e-4f ? flat * (1.0f / size) : Vec{ 0, 1, 0 };
			const auto to = flat * std::sqrt(1.0f - up * up) + Vec{ 0, 0, up };
			out[a_bone].turn = ArmReach::LocalTurn(now[JOINTS[a_bone].parent].turn, ArmReach::Swung(now[a_bone].turn, along, to));
		};
		for (const auto arm : { kLeftUpperArm, kRightUpperArm }) {
			keep(arm, length(arm + 1), ELBOW_OVER);
			keep(arm + 1, length(arm + 2) + length(arm + 3) + length(arm + 4), WRIST_OVER);
			keep(arm + 4, HAND_LONG, FINGERS_OVER);
		}
		for (const auto thigh : { kLeftThigh, kRightThigh }) {
			keep(thigh, length(thigh + 1), KNEE_OVER);
			keep(thigh + 1, length(thigh + 2), ANKLE_OVER);
			keep(thigh + 2, FOOT_LONG, TOES_OVER);
		}
		const auto all = InActor(out);
		float      lowest = all[kCom].place.z;
		for (const auto& bone : all) {
			if (!ArmReach::Finite(bone.place)) {
				return false;
			}
			lowest = std::min(lowest, bone.place.z);
		}
		out[kCom].place.z += std::max(0.0f, LOWEST * weight - lowest);
		a_bones = out;
		return true;
	}

	// Takes the crawl out of what the bones hold: each turn (and the body's place) that is still the one laid goes back to the
	// game's own. What the engine wrote since stays.
	inline void TakeOut(Bones& a_now, const Bones& a_was, const Bones& a_laid)
	{
		const auto same = [](const Vec& a, const Vec& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
		for (std::size_t i = 0; i < kBones; ++i) {
			const auto& turn = a_laid[i].turn;
			if (same(a_now[i].turn.row[0], turn.row[0]) && same(a_now[i].turn.row[1], turn.row[1]) && same(a_now[i].turn.row[2], turn.row[2])) {
				a_now[i].turn = a_was[i].turn;
			}
		}
		if (same(a_now[kCom].place, a_laid[kCom].place)) {
			a_now[kCom].place = a_was[kCom].place;
		}
	}

	// Whether a_actor is shown crawling while they are down and their place changes. Asked every frame they are down; it ends by
	// itself once they are not. Main thread.
	void Allow(RE::Actor* a_actor, bool a_may);

	// The crawls end in the ordinary way: the session is over. Main thread.
	void LetGo();

	// The world was loaded: ours ends at our player's next step, and no other is left. Main thread.
	void OnGameLoaded();

	// An actor that is gone, by form ID: another may be given it. Never read, and any thread.
	void Forget(std::uint32_t a_formId);

	// The animation of a_actor just stepped by a_seconds. Any thread steps one; nothing while nobody may crawl.
	void AfterAnimation(RE::Actor* a_actor, float a_seconds);

	std::string Describe();
}
