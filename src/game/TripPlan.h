#pragma once

#include "game/FriendBotPlan.h"
#include "game/PadPlan.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

// `travelto`: our player walks a long way to a reference by itself, on the engine's own pathing, for the test rig (dev
// channel only). `walkto` (VirtualPad.h) pushes the stick straight at its target and stops at the first wall; this gives the
// AI-driven player the friend bot's Travel package (FriendBot.cpp), so it goes around things as an NPC does. One place at a
// time: to go into another cell or worldspace, travel to the load door and use it. Never a teleport.
//
// The friend bot's file drives the player for both, and only one of the two is on at a time. What a trip decides is here,
// free of the game, so it is unit tested.
namespace TripPlan
{
	using Clock = FriendBotPlan::Clock;

	inline constexpr std::string_view USAGE = "usage: travelto <refHex> [radius] [timeoutS] | travelto stop | travelto";

	inline constexpr float RADIUS = 200.0f;                      // how near is there, unless told
	inline constexpr auto  TIMEOUT = std::chrono::seconds(600);  // a trip's end, unless told
	inline constexpr int   LONGEST = 3600;                       // the longest timeout, in seconds

	// A package ends short of a place the navmesh doesn't reach (a door set in a wall, FriendBotPlan's DOOR_STALL_REACH): a trip
	// that stands still this near has got as near as it will.
	inline constexpr float NEAR_ENOUGH = FriendBotPlan::DOOR_STALL_REACH;
	// Standing still: moved less than STILL_MOVE in STILL. The package is then made again, and after STILL_TRIES of those with no
	// move in between the trip is stuck.
	inline constexpr float STILL_MOVE = 64.0f;
	inline constexpr auto  STILL = std::chrono::seconds(8);
	inline constexpr int   STILL_TRIES = 3;
	// One enemy is fought this long on a trip, all its fights together. One that still stands then (it can't be hurt, or our
	// shots don't reach it) is passed over from there on, so a trip never spends all its time on it.
	inline constexpr auto FIGHT_LONGEST = std::chrono::seconds(60);
	// Our player in no cell, with no loading screen up: the engine took them out of the world (seen once in a long walk, cause not
	// known), and nothing brings them back. The trip ends then instead of waiting out its time.
	inline constexpr auto OUT_LONGEST = std::chrono::seconds(10);

	struct Command
	{
		enum class Kind : std::uint8_t
		{
			kStatus,
			kGo,
			kStop,
		};
		Kind                 kind = Kind::kStatus;
		std::uint32_t        ref = 0;
		float                radius = RADIUS;
		std::chrono::seconds timeout = TIMEOUT;
	};

	inline std::variant<Command, std::string> Parse(std::string_view a_args)
	{
		const auto words = FriendBotPlan::Words(a_args);
		const auto error = [](std::string_view a_what) { return std::format("error: {}; {}", a_what, USAGE); };
		Command    command;
		if (words.empty()) {
			return command;
		}
		if (words[0] == "stop") {
			if (words.size() != 1) {
				return error("too many words");
			}
			command.kind = Command::Kind::kStop;
			return command;
		}
		const auto ref = PadPlan::FormId(words[0]);
		if (!ref || *ref == 0) {
			return error("the target is a reference's form id");
		}
		if (words.size() > 3) {
			return error("too many words");
		}
		command.kind = Command::Kind::kGo;
		command.ref = *ref;
		if (words.size() > 1) {
			const auto radius = PadPlan::Number(words[1]);
			if (!radius || !(*radius >= 1.0f)) {
				return error("radius is 1 or more");
			}
			command.radius = *radius;
		}
		if (words.size() > 2) {
			const auto seconds = PadPlan::Number(words[2]);
			if (!seconds || !(*seconds >= 1.0f) || *seconds > static_cast<float>(LONGEST)) {
				return error(std::format("timeout is seconds, 1 to {}", LONGEST));
			}
			command.timeout = std::chrono::seconds(static_cast<int>(*seconds));
		}
		return command;
	}

	// What the game says this frame: the friend bot's own facts, and the goal.
	struct Facts
	{
		FriendBotPlan::Facts player;            // our player's half and the enemy to fight; the host's half is not read
		bool                 goalThere = false; // the reference exists, not disabled or deleted
		FriendBotPlan::Place goalPlace;
		FriendBotPlan::Point goalAt;
	};

	enum class Action : std::uint8_t
	{
		kNone,
		kRelease,  // AI-driven off, the made package dropped, the pad let go
		kTravel,   // AI-driven on, a Travel package to the goal
		kFight,    // let go of the AI; the pad aims at the target and fires (every frame of a fight)
	};

	struct Decision
	{
		Action      action = Action::kNone;
		std::string log;  // a line for the plugin log, or "" for none
		bool        describe = false;  // say in the log what our player is doing: they stand still or are out of the world
	};

	class Trip
	{
	public:
		std::string Start(Clock::time_point a_now, const Command& a_command)
		{
			*this = Trip{};
			command = a_command;
			started = a_now;
			on = true;
			return std::format("travel to {:08X}, radius {:.0f}, up to {} s", command.ref, command.radius, command.timeout.count());
		}

		// Ends a trip that is on; the next Step has nothing left to do, so the glue lets go of the player itself.
		std::string End(std::string_view a_how)
		{
			if (!on) {
				return {};
			}
			on = false;
			last = std::format("{} (ref {:08X}, {:.0f} away, {:.0f} walked, {} packages, {} fights)", a_how, command.ref, away, walked, packages, fights);
			return last;
		}

		[[nodiscard]] bool               On() const { return on; }
		[[nodiscard]] std::uint32_t      Ref() const { return command.ref; }
		[[nodiscard]] const std::string& Last() const { return last; }

		// Let go for a save, the Pip-Boy key or a load: a package again once a_for has passed.
		void LetGoFor(Clock::time_point a_now, Clock::duration a_for)
		{
			if (!holdUntil || a_now + a_for > *holdUntil) {
				holdUntil = a_now + a_for;
			}
			driving = false;
		}
		// The package is gone (a save or a load let go of it): the next frame makes another.
		void Renew() { driving = false; }

		[[nodiscard]] std::string Status(Clock::time_point a_now) const
		{
			if (!on) {
				return std::format("not travelling; last: {}", last.empty() ? "none" : last);
			}
			return std::format("travelling to {:08X}: {:.0f} away, {:.0f} walked, {:.0f} s, {}{}", command.ref, away, walked,
				std::chrono::duration<float>(a_now - started).count(), fighting ? "fighting" : pause.empty() ? "on the way" : "waiting: ", fighting ? "" : pause);
		}

		// One frame.
		Decision Step(Clock::time_point a_now, const Facts& a_facts)
		{
			if (!on) {
				return {};
			}
			const auto& me = a_facts.player;
			if (me.inGame && !me.loading) {
				if (seen) {
					const float step = FriendBotPlan::Distance(me.us, *seen);
					// A jump no walk makes in a frame (a load, a script's move) isn't walked.
					walked += step < 500.0f ? step : 0.0f;
				}
				seen = me.us;
				if (a_facts.goalThere) {
					away = FriendBotPlan::Distance(me.us, a_facts.goalAt);
				}
			}
			if (me.inGame || me.loading) {
				outSince.reset();
			} else if (!outSince) {
				outSince = a_now;
			} else if (a_now - *outSince >= OUT_LONGEST) {
				auto ended = Ended("our player is in no cell");
				ended.describe = true;
				return ended;
			}
			if (a_now - started >= command.timeout) {
				return Ended("timed out");
			}
			auto why = FriendBotPlan::PauseReason(me);
			if (why.empty() && holdUntil && a_now < *holdUntil) {
				why = "let go for the engine";
			}
			if (!why.empty()) {
				still.reset();
				fighting = false;
				driving = false;
				if (pause == why) {
					return {};
				}
				pause = why;
				return { Action::kRelease, std::format("waiting: {}", pause), !me.inGame && !me.loading };
			}
			holdUntil.reset();
			pause.clear();
			if (!a_facts.goalThere) {
				return Ended("the target is gone");
			}
			if (!(a_facts.goalPlace == me.ourPlace)) {
				return Ended("the target is in another place now");
			}

			auto& fought = foughtFor[me.target.value_or(0)];
			if (me.target && fighting && fought < FIGHT_LONGEST) {
				fought += (std::min<Clock::duration>)(a_now - lastTargetAt, std::chrono::seconds(1));
				if (fought >= FIGHT_LONGEST) {
					fighting = false;
					return Go(a_facts, std::format("{:08X} still stands after {} s of fighting: passed over", *me.target, FIGHT_LONGEST.count()));
				}
			}
			if (me.target && fought < FIGHT_LONGEST) {
				lastTargetAt = a_now;
				const bool begun = !fighting;
				fighting = true;
				driving = false;
				still.reset();
				tries = 0;
				fights += begun ? 1 : 0;
				return { Action::kFight, begun ? std::format("fight {:08X} on the way", *me.target) : std::string{} };
			}
			if (fighting && a_now - lastTargetAt < FriendBotPlan::FIGHT_GRACE) {
				return { Action::kFight, {} };
			}
			fighting = false;

			if (away <= command.radius) {
				return Ended("arrived");
			}
			if (!still || FriendBotPlan::Distance(me.us, stillAt) > STILL_MOVE) {
				stillAt = me.us;
				tries = still ? 0 : tries;
				still = a_now;
			}
			if (driving && a_now - *still >= STILL) {
				if (away <= NEAR_ENOUGH) {
					return Ended("arrived as near as the ground goes");
				}
				Decision decision;
				if (++tries >= STILL_TRIES) {
					decision = Ended("stuck");
				} else {
					still = a_now;
					decision = Go(a_facts, std::format("stood still for {} s, a new package (try {} of {})", STILL.count(), tries + 1, STILL_TRIES));
				}
				decision.describe = true;
				return decision;
			}
			if (!driving) {
				return Go(a_facts, std::format("on the way, {:.0f} to go", away));
			}
			if (FriendBotPlan::Distance(a_facts.goalAt, goalAt) >= FriendBotPlan::TRAVEL_RENEW_DISTANCE) {
				return Go(a_facts, {});  // it moves (an NPC)
			}
			return {};
		}

	private:
		Decision Ended(std::string_view a_how)
		{
			return { Action::kRelease, End(a_how) };
		}
		Decision Go(const Facts& a_facts, std::string a_log)
		{
			driving = true;
			goalAt = a_facts.goalAt;
			++packages;
			return { Action::kTravel, std::move(a_log) };
		}

		Command                             command;
		bool                                on = false;
		bool                                driving = false;  // our package is the player's
		bool                                fighting = false;
		Clock::time_point                   started{};
		Clock::time_point                   lastTargetAt{};
		std::optional<Clock::time_point>    holdUntil;
		std::optional<Clock::time_point>    outSince;  // since when our player is in no cell with no load on
		std::optional<Clock::time_point>    still;    // since when no STILL_MOVE from stillAt
		FriendBotPlan::Point                stillAt;
		int                                 tries = 0;
		FriendBotPlan::Point                goalAt;   // where the goal was when the package was made
		std::optional<FriendBotPlan::Point> seen;     // our place last frame
		float                               away = 0.0f;
		float                               walked = 0.0f;
		std::uint32_t                       packages = 0;
		std::uint32_t                       fights = 0;
		std::map<std::uint32_t, Clock::duration> foughtFor;  // each enemy's, up to FIGHT_LONGEST
		std::string                         pause;
		std::string                         last;
	};
}
