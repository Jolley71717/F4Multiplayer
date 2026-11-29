#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

#include "Protocol.h"
#include "game/StandInSeat.h"

// A friend riding an actor: a vertibird, as a passenger or on its door gun, or anything else the engine seats a player on
// an actor for. The engine seats them there as in furniture (their sit state says so, and the furniture it names is the
// actor), but StandInSeat never puts a stand-in in a seat on an actor, so their stand-in used to follow their reported
// spot like any other: its legs walked at the vertibird's speed and it fell between frames, in mid-air beside the bird
// (GitHub #677). Their status names the ride (Protocol::Ride: the actor, its race, and their spot in its own frame), and
// their stand-in rides with them: put at its spot every update with its legs still, never falling, jumping or swimming,
// whatever its states' speed and flags say (Puppets::Motion::riding). Where our game has that actor too, where theirs is
// (our copy of their spawn: a vertibird in a fight is shared as any fighting NPC; or the plugin's own reference), the spot
// is their spot in our actor's frame, so it rides in our copy of the bird rather than trailing it by what the two kinds of
// state lag apart (Attach). Else it rides at the spot their states give.
//
// The stand-in is not seated in our copy through the furniture path (StandInSeat's ways in): that needs the copy flown by
// their game's states (a vertibird a flare called is shared with nobody until it fights), and a stand-in on our own bird's
// seat could take the one our player is to board. Riding one bird together is its own, larger job; this keeps to what
// each game shows of the other's rider, and the status's vehicle and spot are what that job would seat it by. Kept free of
// the game so it can be tested.
namespace StandInRide
{
	struct Vec
	{
		float x = 0, y = 0, z = 0;

		bool operator==(const Vec&) const = default;
	};

	// A reference's place in the world, as its 3D root's world transform has it (NiTransform: a point p in that frame is at
	// rotate * p * scale + translate). The engine's own rotation is used both ways, so the riders' spot needs no convention
	// of ours: out with its transpose, back with it.
	struct Frame
	{
		std::array<std::array<float, 3>, 3> rotate{ { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } } };
		Vec                                 translate;
		float                               scale = 1.0f;
	};

	// Read from an NiTransform (a_transform.rotate.entry[row][column], .translate, .scale), or anything shaped like one.
	template <class T>
	Frame FrameOf(const T& a_transform)
	{
		Frame frame;
		for (std::size_t row = 0; row < 3; ++row) {
			for (std::size_t column = 0; column < 3; ++column) {
				frame.rotate[row][column] = a_transform.rotate.entry[row][column];
			}
		}
		frame.translate = { a_transform.translate.x, a_transform.translate.y, a_transform.translate.z };
		frame.scale = a_transform.scale;
		return frame;
	}

	// A rotation (each row of unit length, each pair at right angles, within a hair) with a sane scale, all finite: what an
	// actor's 3D has. Anything else (a 3D still being built, a physics blow-up) places nobody.
	inline bool Usable(const Frame& a_frame)
	{
		constexpr float TOLERANCE = 0.01f;
		const auto&     r = a_frame.rotate;
		for (const auto& row : r) {
			for (const float v : row) {
				if (!std::isfinite(v)) {
					return false;
				}
			}
		}
		const auto dot = [&](std::size_t a_a, std::size_t a_b) { return r[a_a][0] * r[a_b][0] + r[a_a][1] * r[a_b][1] + r[a_a][2] * r[a_b][2]; };
		for (std::size_t i = 0; i < 3; ++i) {
			if (std::abs(dot(i, i) - 1.0f) > TOLERANCE || std::abs(dot(i, (i + 1) % 3)) > TOLERANCE) {
				return false;
			}
		}
		return Protocol::InWorld(a_frame.translate.x) && Protocol::InWorld(a_frame.translate.y) && Protocol::InWorld(a_frame.translate.z) && std::isfinite(a_frame.scale) &&
		       a_frame.scale >= 0.01f && a_frame.scale <= 100.0f;
	}

	// A spot in the world in the frame's own terms, and back (NiTransform's inverse and itself).
	inline Vec ToLocal(const Frame& a_frame, const Vec& a_world)
	{
		const auto& r = a_frame.rotate;
		const Vec   d{ a_world.x - a_frame.translate.x, a_world.y - a_frame.translate.y, a_world.z - a_frame.translate.z };
		return { (r[0][0] * d.x + r[1][0] * d.y + r[2][0] * d.z) / a_frame.scale, (r[0][1] * d.x + r[1][1] * d.y + r[2][1] * d.z) / a_frame.scale,
			(r[0][2] * d.x + r[1][2] * d.y + r[2][2] * d.z) / a_frame.scale };
	}

	inline Vec ToWorld(const Frame& a_frame, const Vec& a_local)
	{
		const auto& r = a_frame.rotate;
		const float s = a_frame.scale;
		return { (r[0][0] * a_local.x + r[0][1] * a_local.y + r[0][2] * a_local.z) * s + a_frame.translate.x,
			(r[1][0] * a_local.x + r[1][1] * a_local.y + r[1][2] * a_local.z) * s + a_frame.translate.y,
			(r[2][0] * a_local.x + r[2][1] * a_local.y + r[2][2] * a_local.z) * s + a_frame.translate.z };
	}

	inline float Distance(const Vec& a_a, const Vec& a_b) { return std::hypot(a_a.x - a_b.x, a_a.y - a_b.y, a_a.z - a_b.z); }

	// ---- their game: what the status tells ----

	// Our own player, as Party::SampleStatus reads it.
	struct Own
	{
		std::int32_t         sitState = 0;    // DoGetSitSleepState
		bool                 found = false;   // the engine names furniture our player occupies
		bool                 actor = false;   // ... and it is an actor (a vertibird)
		std::uint32_t        ref = 0;         // that actor
		std::uint32_t        spawnId = 0;     // the spawn id our game shares it under, or our copy of a friend's is of (Spawns::IdOf); 0 none
		std::uint32_t        race = 0;        // its race
		std::uint32_t        quest = 0;       // a quest whose alias holds it (a plugin's: Protocol::Ride::quest), 0 none
		std::uint16_t        alias = 0;       // ... that alias
		std::optional<Frame> vehicle;         // its 3D's world transform, while it has 3D
		Vec                  at;              // where our player is
	};

	// On an actor's seat, or on the way onto it. Getting off (want-to-stand, want-to-wake) is off it already: their stand-in
	// walks again as they start to, as StandInSeat stands one up. Any other sit state counts: which one the engine keeps
	// while a player rides was never read on the rig, and the engine naming an actor as what they occupy is what riding is.
	constexpr bool Rides(const Own& a_own)
	{
		using enum StandInSeat::SitState;
		const auto state = static_cast<StandInSeat::SitState>(a_own.sitState);
		return a_own.found && a_own.actor && state != kWantToStand && state != kWantToWake;
	}

	// The ride our status tells, or none. Their spot in the vehicle's frame goes to the unit, so sitting still on it sends no
	// new status however the bird turns; a vehicle whose 3D is not usable, or that names a spot farther off it than any seat,
	// is told as none (they ride at their own spot).
	inline std::optional<Protocol::Ride> Tell(const Own& a_own)
	{
		if (!Rides(a_own)) {
			return std::nullopt;
		}
		Protocol::Ride ride;
		ride.race = Protocol::IsShareableRef(a_own.race) ? a_own.race : 0;
		const auto vehicle = Protocol::IsShareableRef(a_own.ref) ? a_own.ref : Protocol::IsSpawnRef(a_own.spawnId) ? a_own.spawnId : 0u;
		const bool byAlias = vehicle == 0 && Protocol::IsShareableRef(a_own.quest);
		if ((vehicle != 0 || byAlias) && a_own.vehicle && Usable(*a_own.vehicle)) {
			const auto local = ToLocal(*a_own.vehicle, a_own.at);
			Protocol::Ride on = ride;
			on.vehicle = vehicle;
			if (byAlias) {
				on.quest = a_own.quest;
				on.alias = a_own.alias;
			}
			on.x = std::round(local.x);
			on.y = std::round(local.y);
			on.z = std::round(local.z);
			if (on.Valid()) {
				return on;
			}
		}
		return ride;
	}

	// ---- a friend's game: their stand-in ----

	// Their spot in our copy of the vehicle stands this close to the spot their states give, or our copy is somewhere else
	// (our own scene flies our game's bird, or a copy not yet caught up): it rides at their states' spot then. Kept while
	// within KEEP_RANGE, so a bird that banks or climbs at speed, its states and the rider's lagging a little apart, is not
	// let go of and taken back every few frames: the two kinds of state lag apart by a fraction of a second, a few hundred
	// units at a vertibird's speed.
	constexpr float ATTACH_RANGE = 1024.0f;
	constexpr float KEEP_RANGE = 2048.0f;

	inline bool Attach(bool a_attached, float a_distance)
	{
		return std::isfinite(a_distance) && a_distance <= (a_attached ? KEEP_RANGE : ATTACH_RANGE);
	}

	// What our own copy of the vehicle is, as RemotePlayers finds it.
	struct Ours
	{
		bool exists = false;     // the reference their status names, or our copy of their spawn, is an actor here
		bool loaded = false;     // enabled, not deleted, with its 3D
		bool sameSpace = false;  // in the stand-in's cell (inside) or worldspace (outside)
		bool sameRace = false;   // of the race they named, or they named none
		bool usable = false;     // its 3D's transform is usable (Usable)
	};

	// Where the stand-in rides: in our copy of the vehicle (at their spot in its frame), or at the spot their states give,
	// and why, for the log.
	enum class Why
	{
		kInOurCopy,
		kNoVehicle,   // their status names none: their game shares it with nobody (a flare's bird out of a fight)
		kNone,        // we have no such actor
		kNotLoaded,   // ours is disabled, deleted or without 3D
		kElsewhere,   // ours is in another cell or worldspace
		kOtherRace,   // ours is of another race: not the one they ride
		kBad3D,       // ours has no usable transform
		kFar,         // ours is too far from where they are
	};

	// Where the stand-in rides this frame. a_attached: it rode in our copy last frame. a_distance: from their spot in our
	// copy's frame to the spot their states give (only read when the copy is usable).
	inline Why Choose(const Protocol::Ride& a_ride, const Ours& a_ours, bool a_attached, float a_distance)
	{
		if (!a_ride.Named()) {
			return Why::kNoVehicle;
		}
		if (!a_ours.exists) {
			return Why::kNone;
		}
		if (!a_ours.loaded) {
			return Why::kNotLoaded;
		}
		if (!a_ours.sameSpace) {
			return Why::kElsewhere;
		}
		if (!a_ours.sameRace) {
			return Why::kOtherRace;
		}
		if (!a_ours.usable) {
			return Why::kBad3D;
		}
		return Attach(a_attached, a_distance) ? Why::kInOurCopy : Why::kFar;
	}

	constexpr const char* WhyText(Why a_why)
	{
		switch (a_why) {
		case Why::kInOurCopy:
			return "in our copy of it";
		case Why::kNoVehicle:
			return "at their spot: their game shares it with nobody";
		case Why::kNone:
			return "at their spot: we have no such actor";
		case Why::kNotLoaded:
			return "at their spot: ours of it is not loaded";
		case Why::kElsewhere:
			return "at their spot: ours of it is in another cell or worldspace";
		case Why::kOtherRace:
			return "at their spot: ours of it is of another race";
		case Why::kBad3D:
			return "at their spot: ours of it has no usable 3D";
		case Why::kFar:
			return "at their spot: ours of it is too far from where they are";
		}
		return "at their spot";
	}

	// Its states' flags as it rides: never in the air, jumping or swimming (its graph would play the fall; a seated player's
	// character state can read any of them while the bird flies).
	constexpr std::uint8_t RideFlags(std::uint8_t a_flags)
	{
		return static_cast<std::uint8_t>(a_flags & ~(Protocol::kInAir | Protocol::kJumping | Protocol::kSwimming));
	}
}
