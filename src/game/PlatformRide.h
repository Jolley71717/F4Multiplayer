#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>

// A player on something the game's own animation moves (a lift's car). Each game's script moves its own car, a network trip
// apart, and a friend's stand-in was placed where its player reports being: beside our car it sank through the floor on the way
// up and hung at the ceiling on the way down (a player's report, 0.20.4). The player's own body never did: the engine carries a
// character on the body it stands on (bhkCharacterStateOnGround +18EA650, ID 2280907, works in the surface's own velocity,
// controller+0x290).
//
// So a player's state names what they stand on (Protocol::PlayerState::platform: the reference of the character controller's
// support body, the node of its 3D, where they are from it), and a friend's game places the stand-in from its own copy of that
// node. By what is stood on, never by a list of lifts, so it holds for a mod's too.
// Kept free of the game so the rules can be tested; Session.cpp and RemotePlayers.cpp are the game's side.
namespace PlatformRide
{
	// What kind of body is under the player, by its collision layer.
	enum class Body
	{
		kOther,     // loose things (a crate, a corpse), a character, the ground: never named, a friend's copy of it is elsewhere or the same
		kFixed,     // a static's: named only while it is seen to move (a script moves it)
		kAnimated,  // an animated static (a drawbridge), or a static hung on another reference (a lift's car): named always
	};

	constexpr Body BodyOf(std::uint32_t a_layer)
	{
		// RE::COL_LAYER: 1 static, 2 animated static, 3 transparent, 28 small transparent animated.
		return a_layer == 2 || a_layer == 28 ? Body::kAnimated : a_layer == 1 || a_layer == 3 ? Body::kFixed : Body::kOther;
	}

	// What the game reads under the player's feet each sample.
	struct Support
	{
		std::uint32_t ref = 0;  // 0: none a friend's game has (the ground, a thing made at runtime, a character)
		std::string   node;     // empty: the root of the reference's 3D
		float         x = 0, y = 0, z = 0;  // where the node is drawn
		Body          body = Body::kOther;
	};

	// What goes in the state: the reference and node, and the player's place from the node. ref 0: nothing named.
	struct Report
	{
		std::uint32_t ref = 0;
		std::string   node;
		float         dx = 0, dy = 0, dz = 0;
	};

	// A node that moved this much is moving.
	inline constexpr float MOVED = 0.5f;
	// A fixed thing is named for this long after it last moved, so the stand-in stays on it as it settles.
	inline constexpr auto MOVING_FOR = std::chrono::seconds(2);
	// The stand-in is placed from our node only within this of where the player reports being: further, our copy is somewhere
	// else altogether.
	inline constexpr float REACH = 1024.0f;
	// Our node at rest more than APART from the report for APART_FOR: the two cars stand at different floors, and the stand-in
	// goes where its player is. While ours moves it is on its way there, however far behind on a slow connection.
	inline constexpr float APART = 160.0f;
	inline constexpr auto  APART_FOR = std::chrono::seconds(3);
	// A node that moved less than MOVED for this long stands.
	inline constexpr auto STILL = std::chrono::milliseconds(500);
	// A rider whose feet leave the car for a moment (it drops from under them, a hop, a touch of the shaft's wall) is still its
	// rider for this long after they last stood on it, while they stay within HOLD_DRIFT of their place on it. On a fast lift a
	// moment unnamed put the stand-in a whole network trip behind, through the floor (337 units on a slow connection). The longest seen in a game was 755 ms.
	inline constexpr auto  HOLD = std::chrono::milliseconds(2000);
	inline constexpr float HOLD_DRIFT = 256.0f;

	// The sender's side. An animated static is named moving or not: when the friend's car leaves first, a stand-in put on ours only
	// once ours moved would stand in the floor for the trip between.
	class Sender
	{
	public:
		using Clock = std::chrono::steady_clock;

		Report Sample(const Support& a_support, float a_x, float a_y, float a_z, Clock::time_point a_now)
		{
			const auto away = [](float a_v) { return !std::isfinite(a_v) || std::fabs(a_v) > Protocol::PlayerState::MAX_PLATFORM_OFFSET; };
			const float dx = a_x - a_support.x, dy = a_y - a_support.y, dz = a_z - a_support.z;
			if (a_support.ref == 0 || a_support.body == Body::kOther || a_support.node.size() > Protocol::PlayerState::MAX_PLATFORM_NODE || away(dx) || away(dy) || away(dz)) {
				last = {};
				movedAt = {};
				return {};
			}
			if (a_support.ref != last.ref || a_support.node != last.node) {
				last = a_support;
				movedAt = {};
			} else if (std::hypot(a_support.x - last.x, a_support.y - last.y, a_support.z - last.z) > MOVED) {
				last = a_support;
				movedAt = a_now;
			}
			if (a_support.body != Body::kAnimated && (movedAt == Clock::time_point{} || a_now - movedAt > MOVING_FOR)) {
				return {};
			}
			named = Report{ a_support.ref, a_support.node, dx, dy, dz };
			namedAt = a_now;
			return named;
		}

		// For a sample that named nothing: what was named last, from where its node is drawn now (a_node, null when it is gone).
		Report Held(const Support* a_node, float a_x, float a_y, float a_z, Clock::time_point a_now)
		{
			if (named.ref == 0) {
				return {};
			}
			if (a_node) {
				const float dx = a_x - a_node->x, dy = a_y - a_node->y, dz = a_z - a_node->z;
				const float drift = std::hypot(dx - named.dx, dy - named.dy, dz - named.dz);
				// A place that is no number holds nothing: asked first, as some libraries' three-way hypot makes 0 of it.
				if (std::isfinite(dx) && std::isfinite(dy) && std::isfinite(dz) && a_now - namedAt <= HOLD && drift <= HOLD_DRIFT) {
					heldMost = (std::max)(heldMost, std::chrono::duration_cast<std::chrono::milliseconds>(a_now - namedAt));
					driftMost = (std::max)(driftMost, drift);
					return { named.ref, named.node, dx, dy, dz };
				}
			}
			named = {};
			return {};
		}

		// The player sits down or leaves the world: nothing is held.
		void Drop() { named = {}; }

		std::chrono::milliseconds heldMost{};         // the longest it was held, for net status
		float                     driftMost = 0.0f;   // and the farthest off

	private:
		Support           last;
		Clock::time_point movedAt{};
		Report            named;
		Clock::time_point namedAt{};
	};

	struct Node
	{
		float x = 0, y = 0, z = 0;
	};

	// Where the stand-in goes.
	struct Spot
	{
		float x = 0, y = 0, z = 0;
		bool  rode = false;   // from our node; else where they report being
		float apart = 0.0f;   // how far our node's place for them is from where they report being
	};

	// The receiver's side, one friend's stand-in over time. a_node: our copy's node, or null for none.
	class Placer
	{
	public:
		using Clock = std::chrono::steady_clock;

		Spot Place(const Protocol::PlayerState& a_state, const Node* a_node, Clock::time_point a_now)
		{
			const Spot told{ a_state.x, a_state.y, a_state.z, false, 0.0f };
			if (a_state.platform == 0 || !a_node || !std::isfinite(a_node->x) || !std::isfinite(a_node->y) || !std::isfinite(a_node->z)) {
				*this = {};
				return told;
			}
			if (!seen || std::hypot(a_node->x - last.x, a_node->y - last.y, a_node->z - last.z) > MOVED) {
				movedAt = seen ? a_now : movedAt;
				last = *a_node;  // since it last moved this much: a slow car goes less in one frame
				seen = true;
			}
			const bool moving = movedAt != Clock::time_point{} && a_now - movedAt < STILL;
			Spot spot{ a_node->x + a_state.px, a_node->y + a_state.py, a_node->z + a_state.pz, true, 0.0f };
			spot.apart = std::hypot(spot.x - a_state.x, spot.y - a_state.y, spot.z - a_state.z);
			if (spot.apart > REACH) {
				return { told.x, told.y, told.z, false, spot.apart };
			}
			if (spot.apart <= APART || moving) {
				apart = false;
				return spot;
			}
			if (!apart) {
				apart = true;
				apartSince = a_now;
			}
			return a_now - apartSince > APART_FOR ? Spot{ told.x, told.y, told.z, false, spot.apart } : spot;
		}

	private:
		Node              last;
		bool              seen = false;
		bool              apart = false;
		Clock::time_point apartSince{};
		Clock::time_point movedAt{};
	};
}
