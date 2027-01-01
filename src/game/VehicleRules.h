#pragma once

#include "Protocol.h"
#include "game/MotionPath.h"
#include "game/ObjectShare.h"
#include "game/PlacingRules.h"
#include "game/StandInSeat.h"
#include "game/TogetherPose.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>

// A mod's vehicle that a player drives, shown to the others. Such a vehicle is furniture the mod moves with the player sitting
// in it (StandInSeat::Travel), so it is told by what it does, never by a mod's name or ids. What our game says of ours (Sender),
// what it shows of theirs (Shown), and when that may be solid (Solid). No game code, so it can be tested
// (tests/VehicleTests.cpp).
//
// Two things are told. Each player state sent while driving carries where the vehicle is from its driver and how it is turned
// (Protocol::VehiclePose), in the same packet, so the two are never drawn apart. A word of its own (Protocol::Vehicle) says
// which vehicle, and where it stands once they got out.
//
// For the game code that uses these:
// - Check that a told base is furniture in our game before a copy of its model is made. The server only checks that the number
//   is a plugin's.
// - Give Shown::Now how the driver's states draw them (Drawn) even while their stand-in isn't shown, or the vehicle stands at its
//   last place while they are far away. Ask it every frame, and say whether their game loads (LoadingNotice::Track::Now).
// - Give Sender a Seated for furniture only, never for a seat on an actor (a vertibird's). Ask it only while in a session, and
//   Forget once it is left.
// - Solid never turns on while our player is within the box, for a hollow one too: nobody stands on one before it is solid.
namespace VehicleRules
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;
	using PlacingRules::Apart;
	using PlacingRules::Pose;
	using PlacingRules::Turn;

	inline constexpr auto  AGAIN = 2s;         // one that stays as it is, said again: a copy stands only as long as its driver's game says so
	inline constexpr auto  GAP = 250ms;        // between two words of a parked one that is pushed about
	inline constexpr float MOVED = 4.0f;       // units a parked one moved before it is worth a word
	inline constexpr float TURNED = 0.02f;     // radians, about a degree
	inline constexpr auto  SILENCE = 5s;       // no word in this long: gone (two of AGAIN may be lost)
	inline constexpr float JUMP = 256.0f;      // units between two frames: put there, not moved
	inline constexpr float JUMP_DRIVEN = MotionPath::JUMP_DRIVEN;  // ... and of one driven: the fastest go 256 in a frame below 20 a second
	// How our player's middle is held against its box (Within). To become solid they are clear of it by this much; to be let out
	// they are in it by that much, so one who leans on its side isn't: the box is a little larger than the shape.
	inline constexpr float CLEAR_BY = 20.0f;
	inline constexpr float INSIDE_BY = -30.0f;
	inline constexpr float MIDDLE = 60.0f;       // units over their feet
	inline constexpr auto  STOOD = 500ms;        // who stood on it this lately still does, as far as becoming solid again goes
	inline constexpr auto  JUMPED = 2s;         // ... and is on their way back down to it, as far as being stuck in it goes
	inline constexpr auto  INSIDE_FOR = 500ms;  // our player inside its shape this long: it lets them out
	inline constexpr std::size_t KINDS_KEPT = 256;
	// Lower than this, nobody walks about in it: one whose middle is well within its box is stuck in it. The shape's own flags
	// don't tell: a car made of several pieces has a ferry's (the first run in a game).
	inline constexpr float WALKED_IN = 180.0f;
	inline constexpr float HIPS_REST = 3.0f;       // units hips at rest may sway
	inline constexpr auto  HIPS_REST_FOR = 1s;     // ... for this long: seated, no longer getting in
	inline constexpr float SHIFT_MOST = 64.0f;     // units a stand-in is put from its driver's place: further is no seat's pose
	inline constexpr float SHIFT_UP_MOST = 20.0f;  // ... and up or down: one who stands at the wheel is no reason to sit in the air
	inline constexpr float RIDER_UP_MOST = 50.0f;  // ... for a passenger, told of by hips that sit: a motorcycle's seats are 31 over the place its mod names
	inline constexpr float SHIFT_SPEED = 60.0f;    // ... units a second on the way there

	struct Place
	{
		std::uint32_t cell = 0;  // an interior's, or 0 outside
		std::uint32_t worldspace = 0;
		Pose          pose;
	};

	// The furniture our player uses now, as the game has it.
	struct Seated
	{
		std::uint32_t        ref = 0;   // ours of it, never sent: most are made as the game runs
		std::uint32_t        base = 0;  // a plugin's
		Place                place;
		std::array<float, 3> player{};  // where our player's state has them this frame
		std::optional<std::array<float, 3>> hips;  // ... and their hips from there (HipsFrom), when they are drawn so
	};

	// Where somebody's hips are as they sit: known once they rest, as they climb in and settle first.
	class Hips
	{
	public:
		// One look, or none (not seen this time).
		void Look(const std::optional<std::array<float, 3>>& a_at, Clock::time_point a_now)
		{
			if (!a_at || !std::ranges::all_of(*a_at, [](float a_v) { return std::isfinite(a_v) && std::abs(a_v) <= Protocol::Vehicle::MAX_HIPS; })) {
				since.reset();
				return;
			}
			if (!since || Apart(from, *a_at) > HIPS_REST) {
				from = *a_at;
				since = a_now;
				return;
			}
			if (a_now - *since >= HIPS_REST_FOR && (!rest || Apart(*rest, from) > HIPS_REST)) {
				rest = from;
			}
		}

		void Forget() { *this = {}; }

		[[nodiscard]] const std::optional<std::array<float, 3>>& Rest() const { return rest; }

	private:
		std::array<float, 3>                from{};
		std::optional<Clock::time_point>    since;
		std::optional<std::array<float, 3>> rest;
	};

	// Where somebody is in a vehicle's own axes. a_vehicle: it, from where they are.
	[[nodiscard]] inline std::array<float, 3> FeetIn(const Pose& a_vehicle)
	{
		const auto           turn = ObjectShare::FromAngles({ a_vehicle.rotation[0], a_vehicle.rotation[1], a_vehicle.rotation[2] });  // [axis]: where that axis of its own points
		std::array<float, 3> out{};
		for (std::size_t axis = 0; axis < 3; ++axis) {
			for (std::size_t i = 0; i < 3; ++i) {
				out[axis] -= turn[axis][i] * a_vehicle.position[i];
			}
		}
		return out;
	}

	// How far a driver's stand-in is put from their place, as it faces, so that its hips are where theirs are.
	class Shift
	{
	public:
		// a_told: theirs; a_own: our stand-in's, in the pose it plays; a_upMost: how far up or down it may go. Without both, or with the two too far apart, it goes back to none.
		const std::array<float, 3>& Frame(const std::optional<std::array<float, 3>>& a_told, const std::optional<std::array<float, 3>>& a_own, Clock::time_point a_now, float a_upMost = SHIFT_UP_MOST)
		{
			std::array<float, 3> want{};
			if (a_told && a_own && Apart(*a_told, *a_own) <= SHIFT_MOST) {
				for (std::size_t i = 0; i < 3; ++i) {
					want[i] = (*a_told)[i] - (*a_own)[i];
				}
				if (std::abs(want[2]) > a_upMost) {
					want[2] = 0.0f;
				}
			}
			const float step = last ? SHIFT_SPEED * std::chrono::duration<float>(a_now - *last).count() : 0.0f;
			last = a_now;
			const float left = Apart(want, now);
			for (std::size_t i = 0; i < 3; ++i) {
				now[i] = left <= step ? want[i] : now[i] + (want[i] - now[i]) * (step / left);
			}
			return now;
		}

		[[nodiscard]] const std::array<float, 3>& Now() const { return now; }

	private:
		std::array<float, 3>             now{};
		std::optional<Clock::time_point> last;
	};

	// A step told as one faces (right, ahead, up), over the ground at a_heading.
	[[nodiscard]] inline std::array<float, 3> Turned(const std::array<float, 3>& a_step, float a_heading)
	{
		const float s = std::sin(a_heading), c = std::cos(a_heading);
		return { a_step[0] * c + a_step[1] * s, a_step[1] * c - a_step[0] * s, a_step[2] };
	}

	// What our game tells the others of the vehicle our player drives, or drove last. One a player: the next replaces it.
	class Sender
	{
	public:
		struct Said
		{
			std::optional<Protocol::Vehicle>     word;   // to be sent now, reliably
			std::optional<Protocol::VehiclePose> state;  // goes in this frame's player state
		};

		// a_seated: the furniture they use, or none. a_parked: asked for where the vehicle they got out of is, by its reference:
		// none once it is gone or somebody else's (a raider drives it).
		template <class Parked>
		[[nodiscard]] Said Frame(const std::optional<Seated>& a_seated, Parked&& a_parked, Clock::time_point a_now)
		{
			Said out;
			Judge(a_seated, a_now);
			const bool driving = a_seated && (travel.Travelled() || (kinds.contains(a_seated->base) && !Protocol::IsShareableRef(a_seated->ref))) && Protocol::IsShareableRef(a_seated->base);
			if (driving) {
				// (Not of one every game has: a plugin's chair on a ship that sails once would make a vehicle of each such chair.)
				if (kinds.size() < KINDS_KEPT && !Protocol::IsShareableRef(a_seated->ref)) {
					kinds.insert(a_seated->base);
				}
				Protocol::VehiclePose pose;
				for (std::size_t i = 0; i < 3; ++i) {
					pose.offset[i] = a_seated->place.pose.position[i] - a_seated->player[i];
				}
				pose.rotation = a_seated->place.pose.rotation;
				if (pose.Valid()) {
					out.state = pose;
				}
				ref = a_seated->ref;
				base = a_seated->base;
				out.word = Say(Protocol::Vehicle{ .base = a_seated->base, .driving = true, .hips = HipsTold() }, a_now);
				return out;
			}
			if (base == 0) {
				return out;
			}
			// They got out, or sit in something else: it stands where they left it, while our game has it there.
			const std::optional<Place> place = ref != 0 ? a_parked(ref) : std::nullopt;
			auto next = place ? Protocol::Vehicle{ .base = base, .cell = place->cell, .worldspace = place->worldspace, .position = place->pose.position, .rotation = place->pose.rotation } :
			                    Protocol::Vehicle{};
			if (!Protocol::IsSaneVehicle(next)) {
				next = {};
			}
			base = next.base;
			if (base != 0 || told) {  // (the end of one nobody was told of is no news)
				out.word = Say(next, a_now);
			}
			return out;
		}

		// Ours of the one they drive or left standing; 0: none.
		[[nodiscard]] std::uint32_t Ref() const { return ref; }

		// The kind of it they drive or left standing; 0: none.
		[[nodiscard]] std::uint32_t Base() const { return base; }

		// Where their hips are from where they are, as the friends are told, once known.
		[[nodiscard]] const std::optional<std::array<float, 3>>& HipsTold() const { return unseen.Rest() ? unseen.Rest() : hips.Rest(); }

		// Another session, or the same one joined again: nobody there was told of anything, so the next Frame says the one they
		// left standing afresh. The numbers go on, and the kinds that travelled stay known.
		void Forget() { told.reset(); }

		// A load: the world before it is gone, and what was told of it is taken back by the next Frame. Its reference is asked for
		// no more: the number may be another object's in the world loaded.
		void Loaded()
		{
			travel = {};
			ref = 0;
		}

	private:
		struct Body
		{
			std::array<float, 3> feet{};  // in the vehicle's own axes
			std::array<float, 3> hips{};  // from there
		};

		void Judge(const std::optional<Seated>& a_seated, Clock::time_point a_now)
		{
			std::optional<Protocol::Seat> seat;
			if (a_seated) {
				const auto& at = a_seated->place.pose.position;
				seat = Protocol::Seat{ .ref = a_seated->ref, .base = a_seated->base, .x = at[0], .y = at[1], .z = at[2] };
			}
			travel.Hear(seat, a_now);
			if (!a_seated || a_seated->ref != hipsIn) {
				hips.Forget();
				unseen.Forget();
				hipsIn = a_seated ? a_seated->ref : 0;
			}
			hips.Look(a_seated ? a_seated->hips : std::nullopt, a_now);
			if (!a_seated) {
				return;
			}
			// In first person the mod puts them elsewhere in the vehicle (20 back and 11 down on a motorcycle), where nobody sees their
			// body. To the others they sit where they sat, in this one or the last of its kind, so their hips are told from there.
			Pose vehicle{ .rotation = a_seated->place.pose.rotation };
			for (std::size_t i = 0; i < 3; ++i) {
				vehicle.position[i] = a_seated->place.pose.position[i] - a_seated->player[i];
			}
			const auto feet = FeetIn(vehicle);
			if (a_seated->hips && hips.Rest()) {
				if (bodies.size() < KINDS_KEPT || bodies.contains(a_seated->base)) {
					bodies[a_seated->base] = { feet, *hips.Rest() };
				}
				unseen.Forget();
				return;
			}
			const auto body = bodies.find(a_seated->base);
			if (body == bodies.end()) {
				return;
			}
			auto at = body->second.hips;
			for (std::size_t i = 0; i < 3; ++i) {
				at[i] += body->second.feet[i] - feet[i];
			}
			unseen.Look(at, a_now);
		}

		[[nodiscard]] std::optional<Protocol::Vehicle> Say(Protocol::Vehicle a_next, Clock::time_point a_now)
		{
			const bool changes = !told || told->base != a_next.base || told->driving != a_next.driving || told->cell != a_next.cell || told->worldspace != a_next.worldspace || told->hips != a_next.hips;
			const auto quiet = a_now - toldAt;
			const bool moved = !changes && (Apart(told->position, a_next.position) >= MOVED ||
			                                   std::ranges::any_of(std::array{ 0, 1, 2 }, [&](int a_axis) { return std::abs(Turn(told->rotation[a_axis], a_next.rotation[a_axis])) >= TURNED; }));
			if (!changes && !(moved && quiet >= GAP) && quiet < AGAIN) {
				return std::nullopt;
			}
			a_next.sequence = ++sequence;
			told = a_next;
			toldAt = a_now;
			return a_next;
		}

		StandInSeat::Travel              travel;
		Hips                             hips;        // our player's, in the furniture hipsIn
		Hips                             unseen;      // ... in first person, from where they are then
		std::map<std::uint32_t, Body>    bodies;      // by base: where they were in it as their hips were seen last
		std::uint32_t                    hipsIn = 0;
		std::set<std::uint32_t>          kinds;    // bases that travelled in this run of the game: a vehicle from the moment one is got into
		std::uint32_t                    base = 0;  // the one they drive or left standing
		std::uint32_t                    ref = 0;   // ... and ours of it
		std::optional<Protocol::Vehicle> told;     // base 0: they were told it is gone
		Clock::time_point                toldAt{};
		std::uint32_t                    sequence = 0;
	};

	// How a friend is drawn this frame: their state between two they sent, and where the stand-in is put.
	struct Drawn
	{
		std::uint32_t                        cell = 0;
		std::uint32_t                        worldspace = 0;
		std::array<float, 3>                 at{};
		std::optional<Protocol::VehiclePose> vehicle;
	};

	struct View
	{
		std::uint32_t base = 0;
		bool          driving = false;
		Place         place;
	};

	// The others' vehicles: one a player.
	class Shown
	{
	public:
		// False: an old word, passed by a newer one. After SILENCE any number is taken: their game may have started again.
		bool Hear(const Protocol::Vehicle& a_word, Clock::time_point a_now)
		{
			const auto [it, fresh] = vehicles.try_emplace(a_word.playerId);
			auto& vehicle = it->second;
			if (!fresh && a_now - vehicle.heardAt < SILENCE && !Protocol::IsNewerSequence(a_word.sequence, vehicle.word.sequence)) {
				return false;
			}
			if (fresh || vehicle.word.base != a_word.base) {
				vehicle.last.reset();
			}
			vehicle.word = a_word;
			vehicle.heardAt = vehicle.quietFrom = a_now;
			return true;
		}

		// What to show of a player's this frame. a_drawn: how they are drawn now, or none. a_loading: their game loads, and says
		// nothing until that is over: silence counts from its end, so a parked one doesn't vanish under whoever stands on it.
		[[nodiscard]] std::optional<View> Now(std::uint32_t a_player, const std::optional<Drawn>& a_drawn, bool a_loading, Clock::time_point a_now)
		{
			const auto it = vehicles.find(a_player);
			if (it == vehicles.end() || it->second.word.base == 0 || a_now - it->second.quietFrom >= SILENCE) {
				return std::nullopt;
			}
			auto& vehicle = it->second;
			if (a_loading) {
				vehicle.quietFrom = a_now;
			}
			const auto& word = vehicle.word;
			// They are drawn a moment after they were there, so the word that they got out may come before the last of the drive is
			// drawn: it goes on with them until that is over.
			if (a_drawn && a_drawn->vehicle) {
				Place place{ a_drawn->cell, a_drawn->worldspace, { a_drawn->at, a_drawn->vehicle->rotation } };
				for (std::size_t i = 0; i < 3; ++i) {
					place.pose.position[i] += a_drawn->vehicle->offset[i];
				}
				vehicle.last = place;
				return View{ word.base, true, place };
			}
			if (!word.driving) {
				return View{ word.base, false, { word.cell, word.worldspace, { word.position, word.rotation } } };
			}
			// Driving, but no state says where: as they are drawn before the word's state comes, or while none come. It stays put.
			return vehicle.last ? std::optional{ View{ word.base, true, *vehicle.last } } : std::nullopt;
		}

		void Left(std::uint32_t a_player) { vehicles.erase(a_player); }
		void Clear() { vehicles.clear(); }

		// Where the hips of whoever drives theirs are, once told.
		[[nodiscard]] std::optional<std::array<float, 3>> HipsOf(std::uint32_t a_player) const
		{
			const auto it = vehicles.find(a_player);
			return it != vehicles.end() ? it->second.word.hips : std::nullopt;
		}

		// Whose have one that isn't gone, and its base.
		template <class F>
		void Each(F&& a_each) const
		{
			for (const auto& [player, vehicle] : vehicles) {
				if (vehicle.word.base != 0) {
					a_each(player, vehicle.word.base);
				}
			}
		}

	private:
		struct One
		{
			Protocol::Vehicle    word;  // base 0: gone, kept for its number
			Clock::time_point    heardAt{};
			Clock::time_point    quietFrom{};  // heardAt, or the last moment their game was loading
			std::optional<Place> last;  // where the drive last had it
		};

		std::map<std::uint32_t, One> vehicles;
	};

	// The heading of whoever sits in a vehicle turned so: where its nose points over the ground (its own y axis).
	[[nodiscard]] inline float HeadingOf(const std::array<float, 3>& a_rotation)
	{
		const auto nose = ObjectShare::FromAngles({ a_rotation[0], a_rotation[1], a_rotation[2] })[1];
		return std::atan2(nose[0], nose[1]);
	}

	// The driver's stand-in, sitting in the vehicle shown here: an animation of the game's, played on it for as long as they
	// drive (IdleFile). When it is asked for, and when it ends.
	class Sitting
	{
	public:
		struct Facts
		{
			std::uint32_t figure = 0;       // their stand-in; 0: none
			bool          drives = false;   // and their vehicle is shown here: without it they would sit in the air
			bool          able = false;     // it stands ready: no furniture, no power armor, not down, dead or climbing
			bool          lingers = false;  // it still has a file of ours after a stop
			bool          armed = false;    // its weapon is out, or on its way to the holster
			std::optional<float> hips;      // how high its hips rest over its feet since the pose was asked for, at its own size
		};

		enum class Do
		{
			kNothing,
			kPlay,  // then say how it went (Asked)
			kStop,
		};

		[[nodiscard]] Do Frame(const Facts& a_facts, Clock::time_point a_now)
		{
			if (a_facts.figure != figure) {  // another stand-in: nothing of ours is on it
				*this = {};
				figure = a_facts.figure;
			}
			if (figure == 0) {
				return Do::kNothing;
			}
			const float now = std::chrono::duration<float>(a_now.time_since_epoch() % 24h).count();
			if (!a_facts.drives) {
				armedSince.reset();
				retakes = 0;
			} else if (a_facts.armed) {
				armedAt = a_now;
				armedSince = armedSince ? armedSince : std::optional{ a_now };
			}
			if (a_facts.drives && a_facts.able) {
				if (sits && a_facts.hips && *a_facts.hips > SITS_BELOW && retakes < RETAKES && a_now - askedAt >= PLAYS_BY) {
					// The graph took the file and is in another pose all the same: once more from the start.
					++retakes;
					sits = false;
					askAgain = a_now + CALM;
					stop.Begin(now);
					return Do::kStop;
				}
				if (sits || (askAgain && a_now < *askAgain)) {
					return Do::kNothing;
				}
				// Asked for over a holster that still plays, the pose came out bent over, standing (the first run in a game). One whose
				// weapon never goes away sits down all the same.
				if (armedSince && a_now - armedAt < CALM && a_now - *armedSince < ARMED_MOST) {
					return Do::kNothing;
				}
				stop.Cancel();
				return Do::kPlay;
			}
			askAgain.reset();
			if (sits) {
				sits = false;
				stop.Begin(now);
				return Do::kStop;
			}
			// A file that came in after the stop. Not on one that is in something else by now: it ended ours itself.
			return a_facts.able && stop.Due(now) && a_facts.lingers ? Do::kStop : Do::kNothing;
		}

		// What came of kPlay. Refused (it was still getting out of a seat): asked again after ASK_AGAIN.
		void Asked(bool a_taken, Clock::time_point a_now)
		{
			sits = a_taken;
			askedAt = a_now;
			askAgain = a_taken ? std::nullopt : std::optional{ a_now + ASK_AGAIN };
		}

		[[nodiscard]] bool Sits() const { return sits; }
		// The pose was asked for again because its hips showed another one, this often in this drive.
		[[nodiscard]] int Retakes() const { return retakes; }
		// Nothing left to do for it once they don't drive.
		[[nodiscard]] bool Idle() const { return !sits && !stop.Waiting(); }

		static constexpr auto  ASK_AGAIN = 2s;
		static constexpr auto  CALM = 500ms;       // the holster's own animation goes on for a moment after the weapon is away
		static constexpr auto  ARMED_MOST = 6s;    // DrawMatch has asked a stalled one afresh by then
		static constexpr auto  PLAYS_BY = 3s;      // the file is loaded and the figure sits by then
		static constexpr int   RETAKES = 3;
		static constexpr float SITS_BELOW = 42.0f;  // the pilot's pose has the hips 34 over the feet, the bent one had them at 50

	private:
		std::uint32_t                    figure = 0;
		bool                             sits = false;
		std::optional<Clock::time_point> askAgain;
		std::optional<Clock::time_point> armedSince;
		Clock::time_point                armedAt{};
		Clock::time_point                askedAt{};
		int                              retakes = 0;
		TogetherPose::StopAgain          stop;
	};

	// The collision group of a shown vehicle's bodies: two bodies of one group don't touch. The driver's while they drive, so it
	// doesn't push them about, and its own again once they are out, or they would walk through their own parked car.
	class Group
	{
	public:
		// The one its bodies were given as they went into the world; 0: unknown, and then it is left alone.
		void Added(std::uint32_t a_own) { own = has = a_own; }

		// They are about to be taken out of the world. The group to set on them first, or none: a body put back into the same world
		// still has the last one it was given, so the driver's would be read as its own from then on.
		[[nodiscard]] std::optional<std::uint32_t> Removed()
		{
			const auto was = std::exchange(own, 0);
			return std::exchange(has, 0) != was ? std::optional{ was } : std::nullopt;
		}

		// The group to set now, or none: a change makes the engine redo the bodies' contacts, so only when it changed. a_driver:
		// their stand-in's, 0 while that has none (a body of group 0 touches everything, so that is never set).
		[[nodiscard]] std::optional<std::uint32_t> Next(bool a_driving, std::uint32_t a_driver)
		{
			if (own == 0) {
				return std::nullopt;
			}
			const auto want = !a_driving ? own : a_driver != 0 ? a_driver : has;
			return std::exchange(has, want) != want ? std::optional{ want } : std::nullopt;
		}

		[[nodiscard]] std::uint32_t Has() const { return has; }

	private:
		std::uint32_t own = 0;
		std::uint32_t has = 0;
	};

	// Whether a shown vehicle is solid: only once nobody is inside its shape, so it never closes around a player. One who ends up
	// inside all the same (against a wall, pressed into the ground) is let out after INSIDE_FOR.
	class Solid
	{
	public:
		struct Facts
		{
			std::optional<Place> place;            // where it is shown this frame; none: it isn't
			bool                 driving = false;
			bool                 inside = false;  // our player is within its box
			bool                 hollow = false;  // one may walk about in it (WalkedIn; a ferry): within its box says nothing of being stuck
			bool                 standing = false;  // our player stands on it: they are no more inside than on a roof
		};

		// Whether its body is to be in the world this frame.
		bool Frame(const Facts& a_facts, Clock::time_point a_now)
		{
			if (!a_facts.place) {
				*this = {};
				return false;
			}
			const bool jumped = last && (last->cell != a_facts.place->cell || last->worldspace != a_facts.place->worldspace || Apart(last->pose.position, a_facts.place->pose.position) >= (driven && a_facts.driving ? JUMP_DRIVEN : JUMP));
			last = a_facts.place;
			driven = a_facts.driving;
			if (a_facts.standing) {
				stoodAt = a_now;
			}
			if (jumped) {
				stoodAt.reset();  // it left whoever stood on it behind
				solid = false;  // it is put where it went with its body off, and solid again by the rule below, from the next frame
				insideSince.reset();
				return false;
			}
			// (Whoever jumps in a pickup's bed is over it for a moment, and lands on it.)
			const bool in = a_facts.inside && !a_facts.standing && !(solid && stoodAt && a_now - *stoodAt < JUMPED);
			if (!solid) {
				// Taken off under whoever stands on it (a save), it is solid again before they fall into it.
				solid = !in || (stoodAt && a_now - *stoodAt < STOOD);
				insideSince.reset();
				return solid;
			}
			if (!in || a_facts.hollow) {
				insideSince.reset();
				return true;
			}
			if (!insideSince) {
				insideSince = a_now;
			}
			if (a_now - *insideSince >= INSIDE_FOR) {
				solid = false;
				insideSince.reset();
			}
			return solid;
		}

		// Before a save the body goes: solid again by the rule for a new one, or at once under whoever stood on it.
		void TakenOff()
		{
			solid = false;
			insideSince.reset();
		}

		[[nodiscard]] bool IsSolid() const { return solid; }

	private:
		bool                             solid = false;
		bool                             driven = false;
		std::optional<Place>             last;
		std::optional<Clock::time_point> insideSince;
		std::optional<Clock::time_point> stoodAt;
	};

	// Whether a point is within a vehicle's box, given in its own axes (its model's bound) and grown by a_margin.
	struct Box
	{
		std::array<float, 3> low{};
		std::array<float, 3> high{};
	};

	// Whether one may walk about in it. a_convex: every body of it is one convex shape, which has no inside to be in.
	[[nodiscard]] inline bool WalkedIn(const Box& a_box, bool a_convex)
	{
		return !a_convex && !(a_box.high[2] - a_box.low[2] < WALKED_IN);
	}

	[[nodiscard]] inline bool Within(const Box& a_box, const Pose& a_pose, const std::array<float, 3>& a_point, float a_margin)
	{
		const auto turn = ObjectShare::FromAngles({ a_pose.rotation[0], a_pose.rotation[1], a_pose.rotation[2] });  // [axis]: where that axis of its own points
		for (std::size_t axis = 0; axis < 3; ++axis) {
			float along = 0.0f;
			for (std::size_t i = 0; i < 3; ++i) {
				along += turn[axis][i] * (a_point[i] - a_pose.position[i]);
			}
			if (!(along >= a_box.low[axis] - a_margin && along <= a_box.high[axis] + a_margin)) {
				return false;
			}
		}
		return true;
	}
}
