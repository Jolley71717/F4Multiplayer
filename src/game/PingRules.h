#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "Protocol.h"
#include "game/PingGestures.h"

// Pings: what the crosshair is on, which pings are shown and for how long, and where their marks go on the screen. What
// the key means is PingGestures.h. Kept free of the game so it can be tested; Party.cpp casts the ray and lists what is
// near it, Compass.cpp and UiPingHud.cpp draw the result.
namespace PingRules
{
	using namespace std::chrono_literals;
	using Clock = std::chrono::steady_clock;

	// How long a ping's compass marker stays up. A player's next ping replaces their last one.
	inline constexpr auto LIFETIME = 15s;
	// The least time between two of a player's pings, pressed. More than the server's limit by arrival
	// (Protocol::PING_SERVER_GAP, Server.cpp's handlePing) by more than the network's jitter, so a ping our player sees on
	// their own screen is one the server passes on too.
	inline constexpr auto MIN_GAP = 1s;
	static_assert(MIN_GAP - Protocol::PING_SERVER_GAP >= 200ms, "the server must pass on every ping a game sends");
	// How far the crosshair reaches (about 140 m). Past that, or at the sky, the ping is where the player stands.
	inline constexpr float REACH = 10000.0f;
	// Something nearer the camera than this is the player's own body or weapon, not a target.
	inline constexpr float MIN_ALONG = 40.0f;
	// The crosshair counts as on a target within this angle of its middle, however small or far it is.
	inline constexpr float MIN_ANGLE_DEGREES = 2.0f;
	// A target this far past the surface the ray hit is behind it (the ray often hits the target's own collision,
	// its front a little short of its middle).
	inline constexpr float BEHIND_SLACK = 60.0f;
	// The radii targets are taken to have around their middle: a person (and most creatures), an item on the ground.
	inline constexpr float ACTOR_RADIUS = 45.0f;
	inline constexpr float ITEM_RADIUS = 18.0f;
	// The middle of a person or creature, above its feet.
	inline constexpr float ACTOR_MIDDLE = 60.0f;
	inline constexpr float UNITS_TO_METERS = 0.0142875f;

	struct Vec
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
	};

	[[nodiscard]] inline bool IsFinite(const Vec& a_v)
	{
		return std::isfinite(a_v.x) && std::isfinite(a_v.y) && std::isfinite(a_v.z);
	}

	// Where the crosshair looks: from the camera, along a unit direction.
	struct Ray
	{
		Vec from;
		Vec direction;
	};

	// The ray of a player's look: their heading (radians, 0 along +y, a quarter turn along +x) and their angle x
	// (radians, looking down is positive), as the engine turns them into a direction. Nonsense looks level and ahead.
	[[nodiscard]] inline Ray LookRay(const Vec& a_from, float a_heading, float a_angleX)
	{
		const float heading = std::isfinite(a_heading) ? a_heading : 0.0f;
		const float pitch = -(std::isfinite(a_angleX) ? std::clamp(a_angleX, -1.55f, 1.55f) : 0.0f);
		const float flat = std::cos(pitch);
		return { a_from, { std::sin(heading) * flat, std::cos(heading) * flat, std::sin(pitch) } };
	}

	// The ray through the middle of the screen, where the crosshair is, from the camera the game draws the world with: its
	// place and the way it looks (the first row of its rotation). In third person that camera turns about the player, so
	// their own heading may point somewhere else. Nothing if either is no number, or the way is no direction.
	[[nodiscard]] inline std::optional<Ray> CameraRay(const Vec& a_at, const Vec& a_forward)
	{
		const float length = std::hypot(a_forward.x, a_forward.y, a_forward.z);
		if (!std::isfinite(a_at.x) || !std::isfinite(a_at.y) || !std::isfinite(a_at.z) || (a_at.x == 0.0f && a_at.y == 0.0f && a_at.z == 0.0f) ||
			!std::isfinite(length) || length < 0.5f) {
			return std::nullopt;
		}
		return Ray{ a_at, { a_forward.x / length, a_forward.y / length, a_forward.z / length } };
	}

	[[nodiscard]] inline Vec Along(const Ray& a_ray, float a_distance)
	{
		return { a_ray.from.x + a_ray.direction.x * a_distance, a_ray.from.y + a_ray.direction.y * a_distance, a_ray.from.z + a_ray.direction.z * a_distance };
	}

	// The collision layer the crosshair's ray asks with: the item picker's (L_ITEMPICKER of Fallout4.esm), whose record meets
	// what can be seen and no trigger box, zone or sensor. With none set a ray meets those too, and a ping hung in the air at
	// the edge of one.
	inline constexpr std::uint32_t PICK_LAYER = 40;
	// Such things the ray still meets and goes on past, at most; how far behind each it goes on.
	inline constexpr int   PASSED = 24;
	inline constexpr float PAST = 2.0f;

	// Whether a body of this collision layer (RE::COL_LAYER) is something the player sees, for a ping to stop at. Not: what only
	// tells who is in it, an invisible wall, a character's controller (their limbs are on a layer of their own), and the
	// layers that only ask. One a mod's record adds is taken for solid.
	[[nodiscard]] constexpr bool Seen(std::uint32_t a_layer)
	{
		switch (a_layer) {
		case 6:   // projectile
		case 7:   // spell
		case 12:  // trigger
		case 15:  // not collidable
		case 16:  // cloud trap
		case 18:  // portal
		case 21:  // acoustic space
		case 22:  // actor zone
		case 23:  // projectile zone
		case 24:  // gas trap
		case 27:  // invisible wall
		case 30:  // character controller
		case 31:  // stair helper
			return false;
		default:
			return a_layer < 34 || a_layer == 55 || a_layer > 56;  // 34 to 54 and 56: boxes, sensors and what only asks; 55: clutter
		}
	}

	// Something the crosshair may be on: an NPC, an item or a friend, by its middle and its size.
	struct Candidate
	{
		Protocol::PingKind kind = Protocol::PingKind::kActor;
		std::uint32_t      id = 0;  // the caller's (a reference's form id)
		Vec                middle;
		float              radius = ACTOR_RADIUS;
	};

	// Which candidate the crosshair is on (its index), if any. a_surface: how far along the ray it hit the world, if it
	// did (nothing: the sky, or beyond REACH). A candidate counts when it is in front of the camera, within reach, not
	// behind that surface, and the ray passes within its radius of its middle, or within MIN_ANGLE_DEGREES of it for one
	// that small or far. Of those, the one the ray passes nearest its middle (for its size) wins; at a tie the nearer.
	[[nodiscard]] inline std::optional<std::size_t> ChooseTarget(const Ray& a_ray, std::optional<float> a_surface, std::span<const Candidate> a_candidates)
	{
		const float minTan = std::tan(MIN_ANGLE_DEGREES * 3.14159265f / 180.0f);
		std::optional<std::size_t> best;
		float                      bestScore = 0.0f;
		float                      bestAlong = 0.0f;
		for (std::size_t i = 0; i < a_candidates.size(); ++i) {
			const auto& c = a_candidates[i];
			if (!IsFinite(c.middle) || !std::isfinite(c.radius) || c.radius <= 0.0f) {
				continue;
			}
			const Vec   v{ c.middle.x - a_ray.from.x, c.middle.y - a_ray.from.y, c.middle.z - a_ray.from.z };
			const float along = v.x * a_ray.direction.x + v.y * a_ray.direction.y + v.z * a_ray.direction.z;
			if (along < MIN_ALONG || along > REACH) {
				continue;
			}
			if (a_surface && along - c.radius > *a_surface + BEHIND_SLACK) {
				continue;
			}
			const Vec   off{ v.x - a_ray.direction.x * along, v.y - a_ray.direction.y * along, v.z - a_ray.direction.z * along };
			const float miss = std::sqrt(off.x * off.x + off.y * off.y + off.z * off.z);
			const float allowed = (std::max)(c.radius, along * minTan);
			if (miss > allowed) {
				continue;
			}
			const float score = miss / allowed;
			if (!best || score < bestScore - 0.01f || (std::abs(score - bestScore) <= 0.01f && along < bestAlong)) {
				best = i;
				bestScore = score;
				bestAlong = along;
			}
		}
		return best;
	}

	// Where a ping with no target goes: the surface the crosshair is on, else (the sky, or too far) where the player
	// stands.
	[[nodiscard]] inline Vec SpotFor(const Ray& a_ray, std::optional<float> a_surface, const Vec& a_standing)
	{
		if (a_surface && std::isfinite(*a_surface) && *a_surface >= 0.0f && *a_surface <= REACH) {
			return Along(a_ray, *a_surface);
		}
		return a_standing;
	}

	// One player's ping as shown: until when, and where the target is now (Party moves it with an NPC it follows).
	struct Mark
	{
		Protocol::Ping        ping;
		Clock::time_point     until{};
		PingGestures::Meaning meaning = PingGestures::Meaning::kLook;
		bool                  told = false;  // the HUD's line about it is out

		// Who is on their way to it, in the order they said so, and whether the HUD's line about that is out.
		struct Answer
		{
			std::uint32_t playerId = 0;
			bool          told = false;
		};
		std::vector<Answer> answers;
	};

	// How a ping reads: "look here" at an item lying in the world is "loot".
	[[nodiscard]] inline PingGestures::Reading ReadingOf(const Mark& a_mark)
	{
		return PingGestures::ReadingOf(a_mark.meaning, a_mark.ping.kind == Protocol::PingKind::kItem);
	}

	// The pings shown, at most one per player: a player's next ping replaces their last, and each goes after
	// LIFETIME.
	class Board
	{
	public:
		void Add(const Protocol::Ping& a_ping, Clock::time_point a_now)
		{
			marks[a_ping.playerId] = { a_ping, a_now + LIFETIME };
		}

		// What a player's ping means, that it is gone, or that they are on their way to another's. About one that isn't up any
		// more it is nothing.
		void Word(const Protocol::PingWord& a_word)
		{
			if (a_word.about != 0) {
				const auto to = marks.find(a_word.about);
				if (to != marks.end() && a_word.word == Protocol::PingWord::ON_MY_WAY && a_word.playerId != a_word.about && !Answered(a_word.playerId, a_word.about)) {
					to->second.answers.push_back({ a_word.playerId });
				}
				return;
			}
			const auto it = marks.find(a_word.playerId);
			if (it == marks.end()) {
				return;
			}
			if (a_word.word == Protocol::PingWord::GONE) {
				marks.erase(it);
				return;
			}
			const auto meaning = PingGestures::MeaningOf(a_word.word);
			if (it->second.meaning != meaning) {
				it->second.meaning = meaning;
				it->second.told = false;
			}
		}

		void Expire(Clock::time_point a_now)
		{
			std::erase_if(marks, [&](const auto& a_entry) { return a_entry.second.until <= a_now; });
		}

		// Whether a player is on their way to another's ping.
		[[nodiscard]] bool Answered(std::uint32_t a_playerId, std::uint32_t a_pinger) const
		{
			const auto it = marks.find(a_pinger);
			return it != marks.end() && std::ranges::contains(it->second.answers, a_playerId, &Mark::Answer::playerId);
		}

		// A player left: their ping goes with them, and so does what they answered.
		void Forget(std::uint32_t a_playerId)
		{
			marks.erase(a_playerId);
			for (auto& [pinger, mark] : marks) {
				std::erase_if(mark.answers, [&](const auto& a_answer) { return a_answer.playerId == a_playerId; });
			}
		}

		void Clear()
		{
			marks.clear();
		}

		// The pings still up, by player (call Expire first).
		[[nodiscard]] std::map<std::uint32_t, Mark>& Marks()
		{
			return marks;
		}

		[[nodiscard]] const std::map<std::uint32_t, Mark>& Marks() const
		{
			return marks;
		}

	private:
		std::map<std::uint32_t, Mark> marks;
	};

	// How far above a ping's place its mark hangs: over the head of a person or a creature (whose place is at the feet), and
	// a little over anything else.
	[[nodiscard]] inline Vec MarkSpot(const Protocol::Ping& a_ping)
	{
		const bool stands = a_ping.kind == Protocol::PingKind::kActor || a_ping.kind == Protocol::PingKind::kPlayer;
		return { a_ping.x, a_ping.y, a_ping.z + (stands ? 150.0f : 25.0f) };
	}

	// The crosshair counts as on a mark within this angle of it: about the size it is drawn at.
	inline constexpr float MARK_ANGLE_DEGREES = 2.5f;

	[[nodiscard]] inline bool OnMark(const Ray& a_ray, const Vec& a_mark)
	{
		const Vec   v{ a_mark.x - a_ray.from.x, a_mark.y - a_ray.from.y, a_mark.z - a_ray.from.z };
		const float length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
		const float along = v.x * a_ray.direction.x + v.y * a_ray.direction.y + v.z * a_ray.direction.z;
		return std::isfinite(length) && length > 1.0f && along >= length * std::cos(MARK_ANGLE_DEGREES * 3.14159265f / 180.0f);
	}

	// Whose mark the crosshair is on, of the others' in our player's cell or worldspace: the one nearest its middle.
	[[nodiscard]] inline std::optional<std::uint32_t> FriendsMark(const Ray& a_ray, const std::map<std::uint32_t, Mark>& a_marks, std::uint32_t a_ourId, std::uint32_t a_cell, std::uint32_t a_worldspace)
	{
		std::optional<std::uint32_t> best;
		float                        bestCosine = 0.0f;
		for (const auto& [pinger, mark] : a_marks) {
			const auto spot = MarkSpot(mark.ping);
			if (pinger == a_ourId || mark.ping.cell != a_cell || mark.ping.worldspace != a_worldspace || !OnMark(a_ray, spot)) {
				continue;
			}
			const Vec   v{ spot.x - a_ray.from.x, spot.y - a_ray.from.y, spot.z - a_ray.from.z };
			const float cosine = (v.x * a_ray.direction.x + v.y * a_ray.direction.y + v.z * a_ray.direction.z) / std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
			if (!best || cosine > bestCosine) {
				best = pinger;
				bestCosine = cosine;
			}
		}
		return best;
	}

	// The engine's projection of a point (HUDMenuUtils::WorldPtToScreenPt3): x from the left edge and y from the bottom one,
	// 0 to 1 across the screen, z between 0 and 1 for a point in front of the camera. It divides by how far in front or
	// behind the point is, without the sign, so for one behind x and y are still off to its side. All 0: it is square to the
	// side of the camera, and the engine says nothing.
	struct Screen
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
	};

	// The part of a movie's stage that is on the screen, in its own units.
	struct Stage
	{
		float left = 0.0f;
		float top = 0.0f;
		float right = 1280.0f;
		float bottom = 720.0f;
	};

	// Marks stay this far inside the screen: clear of its edges, and at the bottom of the compass and the meters.
	inline constexpr float EDGE = 60.0f;
	inline constexpr float EDGE_BOTTOM = 130.0f;

	// Where a mark is drawn. edge: its spot is out of view, and it waits at the edge on the side to turn to; angle: that
	// way, in degrees as Flash turns things (0 to the right, 90 down).
	struct Drawn
	{
		float x = 0.0f;
		float y = 0.0f;
		bool  edge = false;
		float angle = 0.0f;
	};

	// Nothing for a spot that is no number. The engine's projection says where, or which way; where it says nothing the way
	// is taken from the look.
	[[nodiscard]] inline std::optional<Drawn> Place(const Ray& a_look, const Vec& a_mark, const Screen& a_screen, const Stage& a_stage)
	{
		if (!IsFinite(a_mark) || !IsFinite(a_look.from) || !IsFinite(a_look.direction)) {
			return std::nullopt;
		}
		const float width = a_stage.right - a_stage.left;
		const float height = a_stage.bottom - a_stage.top;
		const float middleX = a_stage.left + width / 2.0f;
		const float middleY = a_stage.top + height / 2.0f;
		const float left = a_stage.left + EDGE;
		const float right = a_stage.right - EDGE;
		const float top = a_stage.top + EDGE;
		const float bottom = a_stage.bottom - EDGE_BOTTOM;
		float       dx = 0.0f;
		float       dy = 0.0f;
		if (IsFinite({ a_screen.x, a_screen.y, a_screen.z }) && (a_screen.x != 0.0f || a_screen.y != 0.0f || a_screen.z != 0.0f)) {
			const float x = a_stage.left + a_screen.x * width;
			const float y = a_stage.top + (1.0f - a_screen.y) * height;
			if (a_screen.z > 0.0f && a_screen.z < 1.0f && x >= left && x <= right && y >= top && y <= bottom) {
				return Drawn{ x, y };
			}
			dx = x - middleX;
			dy = y - middleY;
		} else {
			// The look's own right and up: level, and square to both.
			const Vec&  f = a_look.direction;
			const float flat = (std::max)(std::sqrt(f.x * f.x + f.y * f.y), 0.001f);
			const Vec   side{ f.y / flat, -f.x / flat, 0.0f };
			const Vec   up{ side.y * f.z, -side.x * f.z, side.x * f.y - side.y * f.x };
			const Vec   v{ a_mark.x - a_look.from.x, a_mark.y - a_look.from.y, a_mark.z - a_look.from.z };
			dx = v.x * side.x + v.y * side.y;
			dy = -(v.x * up.x + v.y * up.y + v.z * up.z);
		}
		if (std::abs(dx) < 0.001f && std::abs(dy) < 0.001f) {
			dy = 1.0f;  // straight behind: either way is as good
		}
		// From the middle that way to the edge.
		const float toX = dx > 0.0f ? (right - middleX) / dx : dx < 0.0f ? (left - middleX) / dx : 1.0e9f;
		const float toY = dy > 0.0f ? (bottom - middleY) / dy : dy < 0.0f ? (top - middleY) / dy : 1.0e9f;
		const float far = (std::min)(toX, toY);
		return Drawn{ std::clamp(middleX + dx * far, left, right), std::clamp(middleY + dy * far, top, bottom), true, std::atan2(dy, dx) * 180.0f / 3.14159265f };
	}

	// Which of the eight compass points (0 N, 1 NE ... 7 NW) an offset points to: dx east, dy north. 0 for an offset
	// that is not a number.
	[[nodiscard]] inline std::size_t BearingIndex(float a_dx, float a_dy)
	{
		if (!std::isfinite(a_dx) || !std::isfinite(a_dy)) {
			return 0;
		}
		float degrees = std::atan2(a_dx, a_dy) * 180.0f / 3.14159265f;
		if (degrees < 0.0f) {
			degrees += 360.0f;
		}
		return static_cast<std::size_t>(std::lround(degrees / 45.0f)) % 8;
	}

	// A distance in whole meters, for the HUD.
	[[nodiscard]] inline long Meters(float a_units)
	{
		return std::isfinite(a_units) ? std::lround(std::abs(a_units) * UNITS_TO_METERS) : 0;
	}
}
