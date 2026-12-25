#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

// Where a friend's stand-in points its gun. A humanoid's arms and gun do not follow the graph's Pitch (in
// RaiderRootBehavior its blend, CameraPitchOffsetBlend, hangs under a child weighted by IsPlayer, 0 on an NPC)
// nor AimPitchCurrent (the aim modifier's own output, an offset from its target, which it writes every frame).
// WeaponBehavior's BSDirectAtModifier nodes (RifleReady_DirectAt and the cover and grenade ones) turn the spine
// and arms toward a point they ask the engine for (BSDirectAtModifierInterface, target type 3). For the player
// that point is REACH units along their heading and looking angle; for an NPC it is the one
// Actor::SetLookAtTarget left in its movement state (the combat code sets it to what the NPC shoots at), or else
// its ExtraDirectAtTarget's place. With no point the modifier blends out and the gun is held level. A stand-in's
// AI is off, so nothing ever gave it one: it is given the point its owner's own game aims the owner's arms at.
// Kept free of the game so it can be tested.
namespace AimPoint
{
	struct Point
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
	};

	// How far ahead the engine puts the player's own aim point (the player's branch of the direct-at target).
	inline constexpr float REACH = 4000.0f;
	inline constexpr float PI = 3.14159265358979f;
	inline constexpr float TO_DEGREES = 180.0f / PI;

	// The pitch a player aims at, degrees up (+) or down (-), from their angle x in radians (looking down is
	// positive), for PlayerState::pitch.
	inline float PitchFromLooking(float a_angleX)
	{
		return std::isfinite(a_angleX) ? -a_angleX * TO_DEGREES : 0.0f;
	}

	// The point REACH units from a_from along a heading (radians, 0 along +y, a quarter turn along +x) and a pitch
	// (degrees up), the way the engine turns the player's angles into a direction. Not-a-number counts as level
	// and ahead; straight up or down is held a degree short, where the heading still means something.
	inline Point Along(const Point& a_from, float a_heading, float a_pitch)
	{
		const float heading = std::isfinite(a_heading) ? a_heading : 0.0f;
		const float pitch = (std::isfinite(a_pitch) ? std::clamp(a_pitch, -89.0f, 89.0f) : 0.0f) / TO_DEGREES;
		const float flat = std::cos(pitch) * REACH;
		return { a_from.x + std::sin(heading) * flat, a_from.y + std::cos(heading) * flat, a_from.z + std::sin(pitch) * REACH };
	}

	// What an aim point says from where an actor stands: the pitch (degrees up) and the heading (radians, 0 to
	// a full turn) it aims at.
	inline float PitchTo(const Point& a_from, const Point& a_to)
	{
		const float dx = a_to.x - a_from.x;
		const float dy = a_to.y - a_from.y;
		return std::atan2(a_to.z - a_from.z, std::sqrt(dx * dx + dy * dy)) * TO_DEGREES;
	}
	inline float HeadingTo(const Point& a_from, const Point& a_to)
	{
		const float heading = std::atan2(a_to.x - a_from.x, a_to.y - a_from.y);
		return heading < 0.0f ? heading + 2.0f * PI : heading;
	}

	inline bool IsFinite(const Point& a_point)
	{
		return std::isfinite(a_point.x) && std::isfinite(a_point.y) && std::isfinite(a_point.z);
	}

	// The pitch a puppet is aimed at between two of its owner's states, a_t of the way from the first to the
	// second. States come ten or twenty times a second, and a gun that jumped to each new pitch as it came stepped
	// up and down a target its owner tracked smoothly; its place and heading are blended between states the same
	// way. Past either end it is held at that end; nonsense counts as level.
	inline float BlendPitch(float a_from, float a_to, float a_t)
	{
		const float from = std::isfinite(a_from) ? a_from : 0.0f;
		const float to = std::isfinite(a_to) ? a_to : 0.0f;
		return std::lerp(from, to, std::isfinite(a_t) ? std::clamp(a_t, 0.0f, 1.0f) : 1.0f);
	}

	// The pitch a mirrored NPC's owner's copy is taken to aim at between two of its states (ActorState::aimPitch as
	// UnpackAimPitch reads it). Between two aims it sweeps as BlendPitch; otherwise it is the later state's, aim or
	// none: a gun coming up or going down is not blended with nothing, the aim modifier eases itself in and out.
	inline std::optional<float> BlendAim(std::optional<float> a_from, std::optional<float> a_to, float a_t)
	{
		if (!a_from || !a_to) {
			return a_to;
		}
		return BlendPitch(*a_from, *a_to, a_t);
	}

	// The aim point a puppet is given each frame, or none. A friend's stand-in aims where its owner aims, from
	// where it stands. A mirrored NPC is not (ForMirror gives it its owner's copy's aim), nor is a puppet whose
	// place is not known.
	inline std::optional<Point> ForPuppet(bool a_standIn, const Point& a_position, float a_heading, float a_pitch)
	{
		if (!a_standIn || !IsFinite(a_position)) {
			return std::nullopt;
		}
		return Along(a_position, a_heading, a_pitch);
	}

	// A mirrored NPC's aim is measured and given from this high above its feet, about a person's shoulders, where
	// its arms turn from. Its owner's copy aims at what it shoots at, often near: a bloatfly 300 units up and 200
	// out is 56 degrees up from the feet but 44 from the shoulders, and the copy's point is REACH away, where the
	// two hardly differ.
	inline constexpr float MIRROR_HEIGHT = 110.0f;

	// The pitch (degrees up) an NPC its owner runs aims at, for ActorState::aimPitch: from MIRROR_HEIGHT above its
	// feet to the point the engine gives its weapon aim (the one its combat AI set), or none while it has none.
	inline std::optional<float> OwnerPitch(const Point& a_feet, const std::optional<Point>& a_aimPoint)
	{
		if (!a_aimPoint || !IsFinite(*a_aimPoint) || !IsFinite(a_feet)) {
			return std::nullopt;
		}
		const float pitch = PitchTo({ a_feet.x, a_feet.y, a_feet.z + MIRROR_HEIGHT }, *a_aimPoint);
		return std::isfinite(pitch) ? std::optional<float>{ pitch } : std::nullopt;
	}

	// Closer than this, flat, to where it stands, an aim point says no way to turn (straight over its head or at its feet).
	inline constexpr float TURN_REACH = 1.0f;

	// How far (radians, clockwise, half a turn at most either way) that aim is turned from the way its body faces, for
	// ActorState::aimTurn. An NPC walks one way and shoots another: sent the pitch alone, its copies fired along the body.
	// 0 with no aim point.
	inline float OwnerTurn(const Point& a_feet, float a_heading, const std::optional<Point>& a_aimPoint)
	{
		if (!a_aimPoint || !IsFinite(*a_aimPoint) || !IsFinite(a_feet) || !std::isfinite(a_heading) ||
			std::hypot(a_aimPoint->x - a_feet.x, a_aimPoint->y - a_feet.y) < TURN_REACH) {
			return 0.0f;
		}
		return std::remainder(HeadingTo(a_feet, *a_aimPoint) - a_heading, 2.0f * PI);
	}

	// The turn between two of its owner's states, the shorter way round. While the earlier one had no aim
	// (a_fromAims false), the later state's, as BlendAim.
	inline float BlendTurn(bool a_fromAims, float a_from, float a_to, float a_t)
	{
		if (!a_fromAims || !std::isfinite(a_from) || !std::isfinite(a_to) || !std::isfinite(a_t)) {
			return std::isfinite(a_to) ? a_to : 0.0f;
		}
		return std::remainder(a_from + std::remainder(a_to - a_from, 2.0f * PI) * std::clamp(a_t, 0.0f, 1.0f), 2.0f * PI);
	}

	// The way (radians, 0 to a full turn) a copy aims and shoots: its own heading, turned as its owner's copy's aim is.
	inline float AimHeading(float a_heading, float a_turn)
	{
		const float heading = std::remainder((std::isfinite(a_heading) ? a_heading : 0.0f) + (std::isfinite(a_turn) ? a_turn : 0.0f), 2.0f * PI);
		return heading < 0.0f ? heading + 2.0f * PI : heading;
	}

	// What a mirrored NPC's aim point is made each frame. Its AI is off, so nothing else gives it one.
	struct MirrorOrder
	{
		enum class Act
		{
			kLeave,  // nothing to do
			kSet,    // give it point
			kClear,  // forget its point (Actor::ClearLookAtTarget)
		};
		Act   act = Act::kLeave;
		Point point{};
	};

	// While its owner's copy aims (a_ownerPitch, from ActorState::aimPitch), the copy is given a point REACH units
	// along a_heading (AimHeading) at that pitch, from MIRROR_HEIGHT above where it stands. While the owner's copy aims at
	// nothing, a point the copy still has (a_hasPoint: its last one from us, or one its own AI set before it was
	// taken over) is forgotten, so an NPC that stopped fighting there lowers its gun here rather than holding the
	// aim. A copy whose place is not known is left as it is.
	inline MirrorOrder ForMirror(std::optional<float> a_ownerPitch, bool a_hasPoint, const Point& a_feet, float a_heading)
	{
		if (!IsFinite(a_feet)) {
			return {};
		}
		if (a_ownerPitch) {
			return { MirrorOrder::Act::kSet, Along({ a_feet.x, a_feet.y, a_feet.z + MIRROR_HEIGHT }, a_heading, *a_ownerPitch) };
		}
		return { a_hasPoint ? MirrorOrder::Act::kClear : MirrorOrder::Act::kLeave, {} };
	}
}
