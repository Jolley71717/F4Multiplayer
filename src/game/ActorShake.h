#pragma once

#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>

// What shakes a watched quest's actor that is there and drawn, for the log (QuestWatch.cpp reads the game, this counts).
// Two players had Ada "glitching out like crazy" at Automatron's campsite, then gone, and a disable and an enable by
// console brought her back. QuestWatch says once a second whether she is there. It can't see her thrown about between
// two looks, nor a body that left the place the game has her at. Several things could do that, and a log of each game has
// to tell them apart:
//   - her physics (a ragdoll knocked about while a copy is put on its runner's path, or a transform that is not finite):
//     the body is far from her place, or not finite, and she is knocked or down;
//   - two games running her in turn: her runner keeps changing;
//   - a copy let go to its own AI and taken back, over and over: mirroring starts and stops, and she jumps;
//   - her 3D made again and again (parts given to a copy, her model reset): her root changes;
//   - none of those, and she still jumps to and fro: something else places her (a scene, a script).
// A copy also shows its runner's shaking, so the two games' lines are read together: jumps in the runner's game too are
// not the copy's fault. Kept free of the game so it can be tested (tests/ActorShakeTests.cpp).
namespace ActorShake
{
	using Clock = std::chrono::steady_clock;

	struct Vec
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
	};

	inline bool Finite(const Vec& a_at)
	{
		return std::isfinite(a_at.x) && std::isfinite(a_at.y) && std::isfinite(a_at.z);
	}

	inline float Between(const Vec& a_one, const Vec& a_other)
	{
		return std::hypot(a_one.x - a_other.x, a_one.y - a_other.y, a_one.z - a_other.z);
	}

	// One frame of an actor with its 3D in.
	struct Sample
	{
		Vec            place;            // where the game has it (data.location)
		Vec            body;             // the bone its body hangs on (none: not judged)
		Vec            drawn;            // the middle of all that is drawn on it: a beam or flame of its own weapon moves that too
		bool           bone = true;      // it has that bone
		std::uintptr_t root = 0;         // its 3D, only compared
		std::uint32_t  runner = 0;       // who runs it in the session (0: nobody)
		bool           mirrored = false; // put where its runner's game has it, by us
		bool           down = false;     // any life state but alive
		bool           knocked = false;  // any knock state (a ragdoll, or getting up from one)
		bool           beaten = false;   // beaten down in a fight and to get up again (DownRules::LIFE_ESSENTIAL_DOWN)
		bool           firing = false;   // its weapon fires
	};

	inline constexpr auto  WINDOW = std::chrono::seconds{ 3 };
	inline constexpr auto  GAP = std::chrono::milliseconds{ 500 };  // no frame for this long (a menu, a load): counted from anew
	inline constexpr auto  AWAY = std::chrono::seconds{ 5 };        // ... for this long, it was gone: steady is said again
	inline constexpr auto  BEATEN_FOR = std::chrono::seconds{ 5 };  // a fall while beaten down, or this soon after, is the fight's
	inline constexpr float JUMP_BASE = 60.0f;                       // a frame's step past this and JUMP_SPEED is a jump,
	inline constexpr float JUMP_SPEED = 1200.0f;                    // units a second (a robot runs at under half of it)
	inline constexpr float BODY_OFF = 400.0f;                       // drawn this far from its place: the body left it
	// In one window. One jump is a placement (a scene's start, a bring-over), and a change or two is a hand-off.
	inline constexpr std::uint32_t JUMPS = 3;
	inline constexpr std::uint32_t CHANGES = 3;
	inline constexpr std::uint32_t OFF_FRAMES = 10;
	inline constexpr int           LINES = 8;  // an actor's, until the next load

	struct Counts
	{
		std::uint32_t frames = 0;
		std::uint32_t jumps = 0;
		std::uint32_t back = 0;       // jumps back the way the one before came
		float         longest = 0.0f;
		std::uint32_t runners = 0;    // changes of runner
		std::uint32_t mirrors = 0;    // mirroring started or stopped
		std::uint32_t rebuilt = 0;    // another root
		std::uint32_t falls = 0;      // changes of down or knocked, but for a fight's (BEATEN_FOR)
		std::uint32_t knocked = 0;    // frames down or knocked
		std::uint32_t bodyOff = 0;    // frames the body was off its place
		float         farthest = 0.0f;       // the bone's
		float         farthestDrawn = 0.0f;  // the middle of all that is drawn: said, never judged
		std::uint32_t firing = 0;     // frames its weapon fired
		std::uint32_t notFinite = 0;  // frames its place or body was no number
	};

	enum class Kind : std::uint8_t
	{
		kSteady,
		kNotFinite,
		kBodyOff,
		kRunners,
		kRebuilt,
		kMirrors,
		kFalls,
		kJumps,
	};

	constexpr std::string_view Name(Kind a_kind)
	{
		switch (a_kind) {
		case Kind::kSteady:
			return "steady";
		case Kind::kNotFinite:
			return "its place or body is not finite";
		case Kind::kBodyOff:
			return "its body is off its place";
		case Kind::kRunners:
			return "its runner keeps changing";
		case Kind::kRebuilt:
			return "its 3D keeps being made again";
		case Kind::kMirrors:
			return "mirroring keeps starting and stopping";
		case Kind::kFalls:
			return "it keeps falling and getting up";
		case Kind::kJumps:
			return "it jumps about";
		}
		return "?";
	}

	// What a window shows, the likelier source of the others first: a runner that changes also starts and stops the mirror
	// and makes it jump, so the jumps alone are named last.
	constexpr Kind Judge(const Counts& a_counts)
	{
		if (a_counts.notFinite > 0) {
			return Kind::kNotFinite;
		}
		if (a_counts.bodyOff >= OFF_FRAMES) {
			return Kind::kBodyOff;
		}
		if (a_counts.runners >= CHANGES) {
			return Kind::kRunners;
		}
		if (a_counts.rebuilt >= CHANGES) {
			return Kind::kRebuilt;
		}
		if (a_counts.mirrors >= CHANGES) {
			return Kind::kMirrors;
		}
		if (a_counts.falls >= CHANGES) {
			return Kind::kFalls;
		}
		return a_counts.jumps >= JUMPS ? Kind::kJumps : Kind::kSteady;
	}

	struct Report
	{
		Kind   kind = Kind::kSteady;
		Counts counts;
		bool   last = false;  // this actor's last line until the next load
	};

	class Book
	{
	public:
		// A frame of a_id. A report at the end of a window that shook, and at the end of the first steady one and of the first
		// steady one after a shaken one or after it was gone, so a log with no shaking says it was looked for.
		std::optional<Report> Frame(std::uint32_t a_id, const Sample& a_now, Clock::time_point a_at)
		{
			auto& actor = actors[a_id];
			if (a_now.beaten) {
				actor.beatenAt = a_at;
			}
			if (!actor.last || a_at - actor.lastAt > GAP) {
				if (actor.last && a_at - actor.lastAt > AWAY) {
					actor.saidSteady = false;
				}
				actor.counts = {};
				actor.stepped = false;
				actor.start = a_at;
			} else {
				Count(actor, a_now, std::chrono::duration<float>(a_at - actor.lastAt).count(), actor.beatenAt && a_at - *actor.beatenAt < BEATEN_FOR);
			}
			actor.last = a_now;
			actor.lastAt = a_at;
			if (a_at - actor.start < WINDOW) {
				return std::nullopt;
			}
			const Report report{ Judge(actor.counts), actor.counts, actor.lines + 1 >= LINES };
			actor.counts = {};
			actor.start = a_at;
			const bool steady = report.kind == Kind::kSteady;
			if (actor.lines >= LINES || (steady && actor.saidSteady)) {
				return std::nullopt;
			}
			actor.saidSteady = steady;
			++actor.lines;
			return report;
		}

		// A load or a new game.
		void Forget() { actors.clear(); }

	private:
		struct Actor
		{
			std::optional<Sample>            last;
			std::optional<Clock::time_point> beatenAt;  // the last frame it was beaten down
			Clock::time_point                lastAt{};
			Clock::time_point                start{};
			Counts                           counts;
			Vec                              step;             // the last jump
			bool                             stepped = false;  // there was one
			bool                             saidSteady = false;
			int                              lines = 0;
		};

		static void Count(Actor& a_actor, const Sample& a_now, float a_seconds, bool a_beaten)
		{
			auto&       counts = a_actor.counts;
			const auto& before = *a_actor.last;
			++counts.frames;
			counts.runners += a_now.runner != before.runner;
			counts.mirrors += a_now.mirrored != before.mirrored;
			counts.rebuilt += a_now.root != before.root;
			counts.falls += !a_beaten && (a_now.down != before.down || a_now.knocked != before.knocked);
			counts.knocked += a_now.down || a_now.knocked;
			counts.firing += a_now.firing;
			if (!Finite(a_now.place) || (a_now.bone && !Finite(a_now.body))) {
				++counts.notFinite;
				return;
			}
			if (a_now.bone) {
				const float off = Between(a_now.body, a_now.place);
				counts.bodyOff += off > BODY_OFF;
				counts.farthest = off > counts.farthest ? off : counts.farthest;
			}
			if (Finite(a_now.drawn)) {
				const float off = Between(a_now.drawn, a_now.place);
				counts.farthestDrawn = off > counts.farthestDrawn ? off : counts.farthestDrawn;
			}
			if (!Finite(before.place)) {
				return;
			}
			const Vec   step{ a_now.place.x - before.place.x, a_now.place.y - before.place.y, a_now.place.z - before.place.z };
			const float length = std::hypot(step.x, step.y, step.z);
			if (length <= JUMP_BASE + JUMP_SPEED * a_seconds) {
				return;
			}
			++counts.jumps;
			counts.longest = length > counts.longest ? length : counts.longest;
			counts.back += a_actor.stepped && step.x * a_actor.step.x + step.y * a_actor.step.y + step.z * a_actor.step.z < 0.0f;
			a_actor.step = step;
			a_actor.stepped = true;
		}

		std::unordered_map<std::uint32_t, Actor> actors;  // the watched references alone (QuestWatch::EXTRAS)
	};
}
