#pragma once

#include "Protocol.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <vector>

// Where two friends stand for a high five or a hug, where their hands go, and what ends it: the arithmetic of Together.cpp.
// Free of the game, so it is tested. Angles as the game keeps them: radians, 0 along +y, a quarter turn along +x.
namespace TogetherPose
{
	using Protocol::TogetherKind;

	struct Vec
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;

		friend constexpr Vec operator+(const Vec& a, const Vec& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
		friend constexpr Vec operator-(const Vec& a, const Vec& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
		friend constexpr Vec operator*(const Vec& a, float b) { return { a.x * b, a.y * b, a.z * b }; }
	};
	inline float Flat(const Vec& a) { return std::hypot(a.x, a.y); }

	// Seen from someone at a_at who faces a_heading: so far to their right, ahead and up.
	inline Vec From(const Vec& a_at, float a_heading, float a_right, float a_ahead, float a_up)
	{
		const float s = std::sin(a_heading);
		const float c = std::cos(a_heading);
		return { a_at.x + c * a_right + s * a_ahead, a_at.y - s * a_right + c * a_ahead, a_at.z + a_up };
	}
	// How far to the right of them a place is.
	inline float RightOf(const Vec& a_at, float a_heading, const Vec& a_place)
	{
		return (a_place.x - a_at.x) * std::cos(a_heading) - (a_place.y - a_at.y) * std::sin(a_heading);
	}

	// Within half a turn either way.
	inline float Wrapped(float a_angle)
	{
		return std::remainder(a_angle, 2.0f * std::numbers::pi_v<float>);
	}

	// ---- what a figure shows -----------------------------------------------------------------------------------------

	// Told to everyone else as a ShotAction, so the others in the session see it too, again every TELL_AGAIN while it lasts: a
	// ShotAction may get lost, and a figure lets go LAPSE after it last heard.
	enum class Pose : std::uint8_t
	{
		kNone,
		kHugRight,   // the one on the right side of a hug (the game's file NPC1)
		kHugLeft,    // the other (NPC2)
		kHighFive,   // once
		kHandLeft,   // the left hand holds a friend's
		kHandRight,
		kKissRight,  // the hug's right side with the head to the friend's (Kiss.h)
		kKissLeft,
	};
	inline constexpr float TELL_AGAIN = 1.0f;  // seconds
	inline constexpr float LAPSE = 3.5f;

	[[nodiscard]] constexpr bool IsKiss(Pose a_pose) { return a_pose == Pose::kKissRight || a_pose == Pose::kKissLeft; }
	// The game's hug plays: a kiss is laid over it.
	[[nodiscard]] constexpr bool IsHug(Pose a_pose) { return a_pose == Pose::kHugRight || a_pose == Pose::kHugLeft || IsKiss(a_pose); }
	[[nodiscard]] constexpr bool IsRightSide(Pose a_pose) { return a_pose == Pose::kHugRight || a_pose == Pose::kKissRight; }
	[[nodiscard]] constexpr bool IsHand(Pose a_pose) { return a_pose == Pose::kHandLeft || a_pose == Pose::kHandRight; }

	// The one goes over into the other with nothing begun anew: the other hand, or a kiss over the hug that plays, or none any more.
	[[nodiscard]] constexpr bool GoesOn(Pose a_from, Pose a_to)
	{
		return (IsHand(a_from) && IsHand(a_to)) || (IsHug(a_from) && IsHug(a_to) && IsRightSide(a_from) == IsRightSide(a_to));
	}

	[[nodiscard]] constexpr std::uint8_t ActionOf(Pose a_pose)
	{
		using namespace Protocol::ShotAction;
		switch (a_pose) {
		case Pose::kHugRight:
			return kHugRight;
		case Pose::kHugLeft:
			return kHugLeft;
		case Pose::kHighFive:
			return kHighFive;
		case Pose::kHandLeft:
			return kHandLeft;
		case Pose::kHandRight:
			return kHandRight;
		case Pose::kKissRight:
			return kKissRight;
		case Pose::kKissLeft:
			return kKissLeft;
		default:
			return kLetGo;
		}
	}
	// None: not one of these.
	[[nodiscard]] constexpr std::optional<Pose> PoseOf(std::uint8_t a_action)
	{
		for (const auto pose : { Pose::kNone, Pose::kHugRight, Pose::kHugLeft, Pose::kHighFive, Pose::kHandLeft, Pose::kHandRight, Pose::kKissRight, Pose::kKissLeft }) {
			if (ActionOf(pose) == a_action) {
				return pose;
			}
		}
		return std::nullopt;
	}

	// ---- where the two stand -----------------------------------------------------------------------------------------

	// What two do in the game's hug: a kiss is one with the heads brought together over it, the same in all else.
	[[nodiscard]] constexpr bool InHug(TogetherKind a_kind) { return a_kind == TogetherKind::kHug || a_kind == TogetherKind::kKiss; }

	// Both games work it out for themselves from where the two stand, each with the lower player id first, and meet in the
	// middle. Each then puts its friend's figure by its own player, not where the friend's game has them: the two pictures
	// may differ by a few units in the world, never in how the two stand to each other.
	struct Meeting
	{
		Vec   us;
		Vec   them;
		float ourHeading = 0.0f;
		float theirHeading = 0.0f;
	};

	// The game's hug (Furniture\CoupleHolding): both face the same way, NPC1 39 units to the right of NPC2 and 5 behind (seen
	// to fit on film), and the files themselves turn the two to each other.
	inline constexpr float HUG_RIGHT = 39.0f;
	inline constexpr float HUG_AHEAD = -5.0f;
	inline constexpr float FIVE_APART = 50.0f;

	inline std::optional<Meeting> Meet(TogetherKind a_kind, std::uint32_t a_ourId, const Vec& a_us, std::uint32_t a_theirId, const Vec& a_them)
	{
		const bool weAreFirst = a_ourId < a_theirId;
		const auto first = weAreFirst ? a_us : a_them;
		const auto second = weAreFirst ? a_them : a_us;
		const auto way = second - first;
		const auto apart = Flat(way);
		if (!std::isfinite(apart) || !std::isfinite(way.z)) {
			return std::nullopt;
		}
		const float bearing = apart > 1.0f ? std::atan2(way.x, way.y) : 0.0f;
		// Each at the height of their own feet: the ground carries them there.
		const Vec middle{ (first.x + second.x) * 0.5f, (first.y + second.y) * 0.5f, a_us.z };
		Vec       one;
		Vec       other;
		float     oneHeading = 0.0f;
		float     otherHeading = 0.0f;
		if (InHug(a_kind)) {
			// The second is NPC1: turned so that they stay on their side.
			oneHeading = otherHeading = Wrapped(bearing - std::atan2(HUG_RIGHT, HUG_AHEAD));
			one = From(middle, oneHeading, -HUG_RIGHT * 0.5f, -HUG_AHEAD * 0.5f, 0.0f);
			other = From(middle, oneHeading, HUG_RIGHT * 0.5f, HUG_AHEAD * 0.5f, 0.0f);
		} else if (a_kind == TogetherKind::kHighFive) {
			oneHeading = Wrapped(bearing);
			otherHeading = Wrapped(bearing + std::numbers::pi_v<float>);
			one = From(middle, bearing, 0.0f, -FIVE_APART * 0.5f, 0.0f);
			other = From(middle, bearing, 0.0f, FIVE_APART * 0.5f, 0.0f);
		} else {
			return std::nullopt;  // hand in hand they walk as they like
		}
		return weAreFirst ? Meeting{ one, other, oneHeading, otherHeading } : Meeting{ other, one, otherHeading, oneHeading };
	}
	[[nodiscard]] constexpr Pose HugOf(TogetherKind a_kind, std::uint32_t a_id, std::uint32_t a_friend)
	{
		if (a_kind == TogetherKind::kKiss) {
			return a_id < a_friend ? Pose::kKissLeft : Pose::kKissRight;
		}
		return a_id < a_friend ? Pose::kHugLeft : Pose::kHugRight;
	}

	// The way there, a_seconds after it began.
	inline constexpr float STEP_LASTS = 0.45f;
	inline float           Eased(float a_part)
	{
		const float part = std::clamp(a_part, 0.0f, 1.0f);
		return part * part * (3.0f - 2.0f * part);
	}
	inline Vec   Between(const Vec& a_from, const Vec& a_to, float a_seconds) { return a_from + (a_to - a_from) * Eased(a_seconds / STEP_LASTS); }
	inline float Turned(float a_from, float a_to, float a_seconds) { return Wrapped(a_from + Wrapped(a_to - a_from) * Eased(a_seconds / STEP_LASTS)); }

	// ---- the hands ---------------------------------------------------------------------------------------------------

	struct Hand
	{
		Vec   at;            // in the world
		float weight = 0.0f;  // 0: the arm as its animation has it, 1: the hand there
	};

	// A high five, seen from one of the two: the right hand goes back, meets the other's between them and comes down.
	inline constexpr float FIVE_BACK = 0.30f;
	inline constexpr float FIVE_CLAP = 0.48f;
	inline constexpr float FIVE_HELD = 0.75f;
	inline constexpr float FIVE_DONE = 1.20f;
	inline constexpr float FIVE_UP = 116.0f;
	inline std::optional<Hand> HighFive(const Vec& a_at, float a_heading, float a_seconds)
	{
		if (!(a_seconds >= 0.0f) || a_seconds >= FIVE_DONE) {
			return std::nullopt;
		}
		const auto back = From(a_at, a_heading, 24.0f, 14.0f, 124.0f);
		const auto clap = From(a_at, a_heading, 0.0f, FIVE_APART * 0.5f, FIVE_UP);
		if (a_seconds < FIVE_BACK) {
			return Hand{ back, Eased(a_seconds / FIVE_BACK) };
		}
		if (a_seconds < FIVE_CLAP) {
			const float part = (a_seconds - FIVE_BACK) / (FIVE_CLAP - FIVE_BACK);
			return Hand{ back + (clap - back) * (part * part), 1.0f };  // faster and faster
		}
		return Hand{ clap, a_seconds < FIVE_HELD ? 1.0f : 1.0f - Eased((a_seconds - FIVE_HELD) / (FIVE_DONE - FIVE_HELD)) };
	}

	// Hand in hand: between the two, at the height of a hanging hand.
	inline constexpr float HANDS_UP = 68.0f;
	inline constexpr float HANDS_IN = 0.4f;  // seconds until the hands are there
	inline Hand            Held(const Vec& a_one, const Vec& a_other, float a_seconds)
	{
		const auto middle = (a_one + a_other) * 0.5f;
		return { { middle.x, middle.y, middle.z + HANDS_UP }, Eased(a_seconds / HANDS_IN) };
	}
	// The hand on the friend's side. The one held already stays until the friend is well past the middle, so it doesn't flicker as
	// they walk one behind the other.
	inline constexpr float SIDE_KEPT = 20.0f;
	inline Pose            HandOn(float a_right, Pose a_now)
	{
		if (IsHand(a_now) && std::abs(a_right) < SIDE_KEPT) {
			return a_now;
		}
		return a_right >= 0.0f ? Pose::kHandRight : Pose::kHandLeft;
	}

	// ---- who kisses whom -----------------------------------------------------------------------------------------------

	// Friends seen kissing, neither of them our player. Their games say which side of a hug each is on, not with whom.
	struct Kisser
	{
		std::uint32_t id = 0;
		bool          right = false;
		Vec           at;
	};
	using Couple = std::array<std::uint32_t, 2>;  // the right one first
	inline constexpr float COUPLE_APART = 80.0f;  // a hug's two stand 39 apart, each where their own game has them
	// A right one with a left one, the nearest two first, so couples side by side stay couples. Nobody is in two, and one whose
	// friend isn't to be seen is in none.
	inline std::vector<Couple> CouplesOf(std::span<const Kisser> a_kissers)
	{
		struct Way
		{
			float  apart = 0.0f;
			Couple who{};
			[[nodiscard]] bool operator<(const Way& a_other) const { return apart != a_other.apart ? apart < a_other.apart : who < a_other.who; }
		};
		std::vector<Way> ways;
		for (const auto& one : a_kissers) {
			for (const auto& other : a_kissers) {
				const auto  way = other.at - one.at;
				const float apart = Flat(way);
				if (one.right && !other.right && apart <= COUPLE_APART && std::abs(way.z) <= COUPLE_APART) {
					ways.push_back({ apart, { one.id, other.id } });
				}
			}
		}
		std::ranges::sort(ways, [](const Way& a_one, const Way& a_other) { return a_one < a_other; });
		std::vector<Couple> out;
		for (const auto& way : ways) {
			const bool taken = std::ranges::any_of(out, [&](const Couple& a_couple) { return a_couple[0] == way.who[0] || a_couple[1] == way.who[1]; });
			if (!taken) {
				out.push_back(way.who);
			}
		}
		return out;
	}

	// ---- whom we mean ------------------------------------------------------------------------------------------------

	inline constexpr float REACH = Protocol::TOGETHER_REACH * 0.9f;  // a little less than the server's: a friend walks on meanwhile
	inline constexpr float LEVEL = 40.0f;                            // a step up or down, not a floor
	inline constexpr float LOOK = 0.7f;                              // the cosine: about 45 degrees from the middle of the view

	struct Near
	{
		std::uint32_t id = 0;
		Vec           at;
	};
	// The friend beside us nearest to the middle of our view. a_from, a_way (of length 1): the camera's look.
	inline std::uint32_t FriendLookedAt(const Vec& a_us, const Vec& a_from, const Vec& a_way, std::span<const Near> a_friends)
	{
		std::uint32_t best = 0;
		float         most = LOOK;
		for (const auto& one : a_friends) {
			const auto apart = one.at - a_us;
			if (!(Flat(apart) <= REACH) || std::abs(apart.z) > LEVEL) {
				continue;
			}
			const auto  to = Vec{ one.at.x, one.at.y, one.at.z + 90.0f } - a_from;
			const float far = std::sqrt(to.x * to.x + to.y * to.y + to.z * to.z);
			const float cosine = far > 1.0f ? (to.x * a_way.x + to.y * a_way.y + to.z * a_way.z) / far : 1.0f;
			if (cosine >= most) {
				most = cosine;
				best = one.id;
			}
		}
		return best;
	}

	// ---- a file that comes in late -------------------------------------------------------------------------------------

	// A hug's file is loaded as it is asked for, so one ended at once may begin after its stop. For two seconds the game looks again
	// whether something of it is left.
	class StopAgain
	{
	public:
		void Begin(float a_now)
		{
			left = TIMES;
			at = a_now + EVERY;
		}
		void Cancel() { left = 0; }
		[[nodiscard]] bool Waiting() const { return left > 0; }
		// Whether it is time to look.
		[[nodiscard]] bool Due(float a_now)
		{
			if (left == 0 || a_now < at) {
				return false;
			}
			--left;
			at = a_now + EVERY;
			return true;
		}

		static constexpr int   TIMES = 8;
		static constexpr float EVERY = 0.25f;  // seconds

	private:
		int   left = 0;
		float at = 0.0f;
	};

	// ---- what ends it ------------------------------------------------------------------------------------------------

	// Our player as they are now. Nobody is left standing in one: whatever is wanted of them, or happens to them, ends it.
	struct Facts
	{
		bool there = true;  // in the world, with a body
		bool down = false;
		bool fighting = false;
		bool powerArmor = false;
		bool drawn = false;      // their weapon is out (and was put away since it began)
		bool hurt = false;       // less health than a frame ago
		bool walks = false;      // the movement keys or the stick
		bool sneaks = false;
		bool seated = false;     // or lying, or at a workbench
		bool inAir = false;      // jumping, falling or swimming
		bool tumbling = false;   // knocked over
		bool scene = false;      // a scene of the story has them
		bool menu = false;       // the Pip-Boy, a talk, a workshop, a terminal, ... (not our own menu)
		bool friendGone = false; // no figure of the friend here
	};
	// Why it ends, or none.
	[[nodiscard]] constexpr const char* Ends(TogetherKind a_kind, const Facts& a_facts)
	{
		if (!a_facts.there) {
			return "our player isn't in the world";
		}
		if (a_facts.down) {
			return "our player is down";
		}
		if (a_facts.fighting) {
			return "a fight";
		}
		if (a_facts.powerArmor) {
			return "power armor";
		}
		if (a_facts.drawn) {
			return "a weapon is drawn";
		}
		if (a_facts.hurt) {
			return "our player was hit";
		}
		if (a_facts.menu) {
			return "a menu";
		}
		if (a_facts.tumbling) {
			return "knocked over";
		}
		if (a_facts.friendGone) {
			return "the friend isn't to be seen";
		}
		if (a_kind == TogetherKind::kHands) {
			return nullptr;  // walking, a jump and a bench are part of it
		}
		if (a_facts.walks) {
			return "our player walks";
		}
		if (a_facts.sneaks) {
			return "our player sneaks";
		}
		if (a_facts.seated) {
			return "furniture";
		}
		if (a_facts.inAir) {
			return "off the ground";
		}
		if (a_facts.scene) {
			return "a scene";
		}
		return nullptr;
	}
}
