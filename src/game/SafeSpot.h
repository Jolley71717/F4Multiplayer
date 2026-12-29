#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <utility>
#include <vector>

// The last safe spot (docs/DESIGN.md, "The whole group down"), the parts with no game in them: the way our player walked,
// and which place on it they start again from when the whole group is down. SkyrimCoop's SafeSpot.h; the game's side is
// SafeSpots.cpp. The sizes are Skyrim's, whose units and human body are near enough ours; the body's width is our player's own.
//
// The way is kept as places STEP apart, in one interior or one worldspace: another one begins it anew. Between two of them our
// player is looked at each frame, too. As a place is kept, a ball swept along the step to it says how it was walked: straight (nothing in
// between), or else by the looks in between (round a corner, or through a gate that has shut since). When they are down the way is
// walked back, and the ball is swept again, along the looks where the straight line is not clear. What stands in it now (a gate, bars, an invisible wall, a door nobody can open), or ground that is gone (a
// bridge drawn up), shut behind them: nothing beyond it is ever taken, so nobody is put outside a room they were shut in.
// A ledge they jumped off is no such thing: from above it they can go the same way again. A move that was no walk (a
// script's, a door's within the cell) is one: nothing says the way is there again.
namespace SafeSpot
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	inline constexpr float       STEP = 96.0f;          // between two places kept
	inline constexpr float       JUMP = 600.0f;         // further than this between two places kept was no walk (a look every LOOK_EVERY)
	inline constexpr auto        LOOK_EVERY = 100ms;    // whether a place is due; the looks in between are taken each frame, or the line between two of them cuts a corner taken closely
	inline constexpr std::size_t MOST = 400;            // places kept: some 38000 units of way
	inline constexpr float       AWAY = 3000.0f;        // from where they fell: the newest place this far is taken
	inline constexpr float       LOOK_STEP = 8.0f;      // a look this near an earlier one of the same step is that one again
	inline constexpr std::size_t MOST_LOOKS = 48;       // in one step: after them a place is kept
	inline constexpr float       BY_SHUT = 64.0f;       // no spot this near the place behind which the way is shut: it may be in the gate
	inline constexpr float       HOSTILE_NEAR = 1500.0f;  // somebody hostile within this: not a safe spot
	inline constexpr float       TRAP_NEAR = 250.0f;
	inline constexpr auto        AGAIN = 120s;          // a new start this soon after the last one is one more in a row
	inline constexpr int         IN_A_ROW = 3;          // ... and after this many there is none: the game's own death

	// One look along a step is a ball swept along it. As wide as our player's own body it can't pass where they can't, whatever
	// the spacing or the scale of a gate's poles: a row of single poles 4 wide and 40 apart leaves 36, and the body is 36 wide.
	// By a corner taken closely the line between two looks comes nearer to it than they did: a piece that was not clear for the
	// body as it was walked is looked along with a narrower ball, one that still can't pass poles of 4 with 28 apart. Only where the
	// land or a fixed thing was in it: a gate or a door met then keeps the body's width.
	inline constexpr float BODY = 18.0f;    // the radius of a human's in Skyrim; the game's side passes our player's own
	inline constexpr float NARROW = 0.72f;  // of the body's

	struct Point
	{
		float x = 0.0f, y = 0.0f, z = 0.0f;
		bool operator==(const Point&) const = default;
	};

	[[nodiscard]] inline float Between(const Point& a_a, const Point& a_b)
	{
		return std::hypot(a_a.x - a_b.x, a_a.y - a_b.y, a_a.z - a_b.z);
	}

	// Where the way is: an interior cell, or a worldspace.
	struct Place
	{
		std::uint32_t cell = 0;
		std::uint32_t worldspace = 0;
		bool operator==(const Place&) const = default;
	};

	// What a ball swept along a step, or a ray, met.
	struct Met
	{
		enum What : std::uint8_t
		{
			kNothing,
			kThing,  // ref: the reference it belongs to, 0 for the land or what belongs to none
			kLater,  // the engine turned the ray away: ask again
			kFar,    // no ground is loaded there: the way back is not known any further
		};
		What          what = kNothing;
		std::uint32_t ref = 0;
		bool          moves = false;  // kThing: a door or an activator is among what it met, which may not have stood so as our player passed
		bool operator==(const Met&) const = default;
	};

	// What one body met belongs to, as far as a way asks.
	enum class Kind : std::uint8_t
	{
		kFixed,     // the land, a static thing, an invisible wall, or whatever else neither opens nor goes
		kActor,     // people and beasts
		kLoose,     // what our player can push or take
		kOpen,      // a door anybody can open
		kShut,      // a locked one, or one whose use a script blocks
		kActivator, // a gate, bars
	};

	// The collision layers that hold no one up: a box or a ball that only tells who is in it. These are the ones the engine
	// names (RE::COL_LAYER: kTrigger, kActorZone, kProjectileZone, kGasTrap). From 48 on the game's collision layer records
	// make them: the game's side adds those its records mark as trigger volumes (a_triggers).
	inline constexpr std::uint64_t TRIGGER_LAYERS = [] {
		std::uint64_t mask = 0;
		for (const int layer : { 12, 22, 23, 24 }) {
			mask |= std::uint64_t{ 1 } << layer;
		}
		return mask;
	}();

	[[nodiscard]] constexpr bool Triggers(std::uint32_t a_layer, std::uint64_t a_triggers) { return a_layer < 64 && (a_triggers >> a_layer & 1) != 0; }

	// Whether a way goes on past it.
	[[nodiscard]] constexpr bool Passes(std::uint32_t a_layer, Kind a_kind, std::uint64_t a_triggers = TRIGGER_LAYERS)
	{
		return Triggers(a_layer, a_triggers) || a_kind == Kind::kActor || a_kind == Kind::kLoose || a_kind == Kind::kOpen;
	}

	[[nodiscard]] constexpr bool Moves(Kind a_kind) { return a_kind == Kind::kShut || a_kind == Kind::kActivator; }

	// What the layer alone says a body is: people and their parts, and what is loose or flies. None: the reference says it.
	[[nodiscard]] constexpr std::optional<Kind> KindOfLayer(std::uint32_t a_layer)
	{
		switch (a_layer) {
		case 8:   // biped
		case 30:  // character controller
		case 32:  // dead biped
		case 33:  // biped without a character controller
		case 56:  // the bumper on a character controller (L_CHARBUMPER, a record of Fallout4.esm)
			return Kind::kActor;
		case 5:   // weapon
		case 6:   // projectile
		case 7:   // spell
		case 11:  // water: they swim, and the ground is under it
		case 19:  // debris
		case 20:
		case 25:  // shell casing
			return Kind::kLoose;
		default:
			return std::nullopt;
		}
	}

	// The exterior cell a coordinate is in.
	[[nodiscard]] inline int GridOf(float a_coord) { return static_cast<int>(std::floor(a_coord / 4096.0f)); }

	// A look: where, and how wide the ball is for which the piece to it was clear as it was walked.
	struct Look
	{
		Point at;
		float wide = 0.0f;
	};

	struct Sample
	{
		Point              at;
		float              heading = 0.0f;
		bool               calm = false;
		bool               shut = false;   // no way back to the one before, for good: something stood in the step with no look to say how it was walked, or no walk led here
		std::uint32_t      by = 0;         // the reference that did
		float              wide = BODY;    // of the piece that ends here
		std::vector<Look>  round;          // the looks in between, where the straight line was not clear
		bool               ground = true;  // there was something to stand on
	};

	struct Found
	{
		std::optional<Sample> spot;
		bool                  shut = false;   // something shut behind them: the spot is on this side of it
		std::uint32_t         by = 0;         // the reference that did (0: the land, none, or a move that was no walk)
		bool                  later = false;  // the engine turned a ray away: nothing is known yet
	};

	class Way
	{
	public:
		// Whether a place is due to be kept: a_calm at a spot kept as not calm, or a step from the last one.
		[[nodiscard]] bool Due(const Place& a_place, const Point& a_at, bool a_calm) const
		{
			if (a_place != place || samples.empty()) {
				return true;
			}
			const auto& last = samples.back();
			return Between(last.at, a_at) >= STEP || looks.size() >= MOST_LOOKS || (a_calm && !last.calm);
		}

		// A look with no place kept: where our player is between two of them. One who goes back and forth has the loop left out.
		// a_body: the radius of our player's own. a_look(from, to, wide): what a ball of that radius meets along there now.
		// True: the way is another now.
		template <class Sweep>
		bool Passed(const Place& a_place, const Point& a_at, float a_body, Sweep&& a_look)
		{
			if (a_place != place || samples.empty()) {
				return false;
			}
			const auto same = std::ranges::find_if(looks, [&](const Look& a_one) { return Between(a_one.at, a_at) < LOOK_STEP; });
			if (same != looks.end()) {
				const bool loop = same + 1 != looks.end();
				looks.erase(same + 1, looks.end());
				return loop;
			}
			looks.push_back({ a_at, Wide(Last(), a_at, a_body, a_look) });
			return true;
		}

		// Keeps a place. What stands in the step to it now, if anything does: with looks in between that is for the search to judge by what stands there then (a blade swings by, a gate opens again).
		template <class Sweep>
		std::optional<Met> Keep(const Place& a_place, Sample a_sample, float a_body, Sweep&& a_look)
		{
			if (a_place != place) {
				samples.clear();
				place = a_place;
			}
			std::optional<Met> stands;
			if (!samples.empty()) {
				const Point last = samples.back().at;
				a_sample.wide = a_body;
				if (Between(last, a_sample.at) > JUMP) {
					a_sample.shut = true;
				} else if (const Met straight = a_look(last, a_sample.at, a_body); straight.what != Met::kNothing) {
					if (!looks.empty()) {
						a_sample.wide = Wide(Last(), a_sample.at, a_body, a_look);
						a_sample.round = looks;
					}
					const Met pieces = looks.empty() ? straight : Along(last, a_sample, a_look);
					if (pieces.what == Met::kThing) {
						stands = pieces;
						a_sample.shut = looks.empty();
						a_sample.by = pieces.ref;
					}
				}
			}
			looks.clear();
			samples.push_back(std::move(a_sample));
			if (samples.size() > MOST) {
				samples.pop_front();
			}
			return stands;
		}

		// The spot to start again from, for one who lies at a_lies. a_look: as above.
		// a_ground(at): whether there is something to stand on. a_safe(at): nobody hostile near, no trap, a loaded cell.
		// The newest calm place AWAY from where they lie; none so far: the furthest of them. None at all: they get up
		// where they lie.
		template <class Sweep, class Ground, class Safe>
		[[nodiscard]] Found Find(const Place& a_place, const Point& a_lies, float a_body, Sweep&& a_look, Ground&& a_ground, Safe&& a_safe) const
		{
			Found found;
			if (a_place != place || samples.empty()) {
				return found;
			}
			// From the last place kept to where they lie: what fell as they came in may lie in it.
			// They lie by a look of theirs, or near that place: how wide they came to it is not known, and they may lie at a wall.
			Met last = a_look(samples.back().at, a_lies, a_body);
			if (last.what == Met::kThing) {
				last = Along(samples.back().at, { .at = a_lies, .wide = a_body * NARROW, .round = looks }, a_look);
			}
			if (last.what != Met::kNothing) {
				found.later = last.what == Met::kLater;
				found.shut = last.what == Met::kThing;
				found.by = last.ref;
				return found;
			}
			std::vector<const Sample*> good;  // calm and safe, on this side of whatever shut
			bool                       enough = false;
			const auto                 furthest = [&](const Point* a_shutBy) {
				const Sample* best = nullptr;
				for (const auto* one : good) {
					if ((!a_shutBy || Between(one->at, *a_shutBy) >= BY_SHUT) && (!best || Between(one->at, a_lies) > Between(best->at, a_lies))) {
						best = one;
					}
				}
				return best ? std::optional{ *best } : std::nullopt;
			};
			const auto shut = [&](const Sample& a_inner, std::uint32_t a_by) {
				found.shut = true;
				found.by = a_by;
				found.spot = furthest(&a_inner.at);
				return found;
			};
			for (std::size_t i = samples.size(); i-- > 0;) {
				const auto& sample = samples[i];
				if (i + 1 < samples.size()) {
					const auto& next = samples[i + 1];
					if (next.shut) {
						return shut(next, next.by);
					}
					const Met now = Along(sample.at, next, a_look);
					if (now.what == Met::kLater) {
						return { .later = true };
					}
					if (now.what == Met::kFar) {
						break;
					}
					if (now.what == Met::kThing) {
						return shut(next, now.ref);
					}
					if (sample.ground && !a_ground(sample.at)) {
						return shut(next, 0);
					}
				}
				if (enough) {
					break;  // the step before the spot is looked at too: it may lie in the gate that shut
				}
				if (sample.calm && sample.ground && (i + 1 < samples.size() || a_ground(sample.at)) && a_safe(sample.at)) {
					good.push_back(&sample);
					enough = Between(sample.at, a_lies) >= AWAY;
				}
			}
			found.spot = furthest(nullptr);
			return found;
		}

		void Clear()
		{
			samples.clear();
			looks.clear();
			place = {};
		}

		[[nodiscard]] std::size_t Size() const { return samples.size(); }

	private:
		[[nodiscard]] const Point& Last() const { return looks.empty() ? samples.back().at : looks.back().at; }

		// For how wide a ball the piece just walked is clear.
		template <class Sweep>
		static float Wide(const Point& a_from, const Point& a_to, float a_body, Sweep&& a_look)
		{
			const Met met = a_look(a_from, a_to, a_body);
			return met.what == Met::kThing && !met.moves ? a_body * NARROW : a_body;
		}

		// The first thing met on the step from a_from to a_to, by the way it was walked.
		template <class Sweep>
		static Met Along(const Point& a_from, const Sample& a_to, Sweep&& a_look)
		{
			Point from = a_from;
			for (const auto& [at, wide] : a_to.round) {
				if (const Met met = a_look(from, at, wide); met.what != Met::kNothing) {
					return met;
				}
				from = at;
			}
			return a_look(from, a_to.at, a_to.wide);
		}

		Place              place;
		std::deque<Sample> samples;
		std::vector<Look>  looks;  // since the last place kept
	};

	// Our downed player put at the new start. One still tumbling is not put there yet: the engine's get-up lays them where
	// their body came to rest, and a move made before that was undone (seen in SkyrimCoop's game). They are there once they have
	// lain there for SETTLE, and are put there again when something took them away.
	class Landing
	{
	public:
		static constexpr float NEAR_ENOUGH = 150.0f;
		static constexpr auto  SETTLE = 300ms;
		static constexpr auto  PUT_EVERY = 500ms;

		enum class Do
		{
			kNothing,
			kPut,
			kThere,  // there, or no move was asked for
		};

		void Begin(const Point& a_to)
		{
			to = a_to;
			putAt.reset();
		}
		void Clear()
		{
			to.reset();
			putAt.reset();
		}
		[[nodiscard]] Do Frame(const Point& a_at, bool a_tumbling, Clock::time_point a_now)
		{
			if (!to) {
				return Do::kThere;
			}
			if (a_tumbling) {
				putAt.reset();
				return Do::kNothing;
			}
			const bool there = Between(*to, a_at) <= NEAR_ENOUGH;
			if (!putAt || (!there && a_now - *putAt >= PUT_EVERY)) {
				putAt = a_now;
				return Do::kPut;
			}
			if (there && a_now - *putAt >= SETTLE) {
				Clear();
				return Do::kThere;
			}
			return Do::kNothing;
		}
		[[nodiscard]] const std::optional<Point>& To() const { return to; }

	private:
		std::optional<Point>             to;
		std::optional<Clock::time_point> putAt;
	};

	// New starts in a row: a spot that is none (they fall again at once) must not go round for ever.
	class Starts
	{
	public:
		[[nodiscard]] bool Left(Clock::time_point a_now) const { return !last || a_now - *last > AGAIN || row < IN_A_ROW; }
		void Began(Clock::time_point a_now)
		{
			row = last && a_now - *last <= AGAIN ? row + 1 : 1;
			last = a_now;
		}
		void Clear()
		{
			row = 0;
			last.reset();
		}
		[[nodiscard]] int Row() const { return row; }

	private:
		int                              row = 0;
		std::optional<Clock::time_point> last;
	};
}
