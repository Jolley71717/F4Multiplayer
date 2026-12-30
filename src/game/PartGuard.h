#pragma once

#include <chrono>
#include <cstdint>
#include <exception>
#include <optional>
#include <string_view>
#include <utility>

#include "Protocol.h"

// Our work of a frame is a list of parts (Session::Frame, RunFrame in main.cpp), and each runs under a guard of its own:
// one that throws is logged by its name and the parts after it still run. Before, one catch around the whole frame
// left out everything after the part that failed, every frame for as long as it failed.
// A guard catches C++ exceptions only. An access violation still ends the game (CrashWatch writes it down).
// Pure rules, unit-tested (tests/PartGuardTests.cpp).
namespace PartGuard
{
	using Clock = std::chrono::steady_clock;

	constexpr auto          SAY_EVERY = std::chrono::seconds(60);  // the same part's failures are logged this often at most
	constexpr auto          GIVE_UP_AFTER = std::chrono::seconds(5);  // failing every time for this long: it won't mend itself
	constexpr std::uint32_t GIVE_UP_TIMES = 20;                       // ...and this often, so one slow frame doesn't count as 5 s

	struct Verdict
	{
		bool say = false;     // log this failure
		bool giveUp = false;  // the part has failed every time for GIVE_UP_AFTER; said again after each further GIVE_UP_AFTER

		bool operator==(const Verdict&) const = default;
	};

	// One part's failures.
	class Watch
	{
	public:
		Verdict Failed(Clock::time_point a_now)
		{
			++failures;
			if (streak++ == 0) {
				since = a_now;
			}
			Verdict out;
			if (!said || a_now - *said >= SAY_EVERY) {
				said = a_now;
				out.say = true;
			}
			if (streak >= GIVE_UP_TIMES && a_now - since >= GIVE_UP_AFTER) {
				streak = 0;  // counted afresh: what giving up asked for may not have worked
				out.giveUp = true;
			}
			return out;
		}

		void Worked() { streak = 0; }

		std::uint32_t Failures() const { return failures; }

	private:
		std::uint32_t                    failures = 0;  // this run of the game
		std::uint32_t                    streak = 0;    // in a row
		Clock::time_point                since{};       // the first of them
		std::optional<Clock::time_point> said;
	};

	// Runs a_work. a_say(what, failures) logs one that threw, when it is due. True: give up on it (Verdict::giveUp).
	template <class Work, class Say>
	bool Run(Watch& a_watch, Clock::time_point a_now, Work&& a_work, Say&& a_say)
	{
		const auto failed = [&](std::string_view a_what) {
			const auto verdict = a_watch.Failed(a_now);
			if (verdict.say) {
				a_say(a_what, a_watch.Failures());
			}
			return verdict.giveUp;
		};
		try {
			std::forward<Work>(a_work)();
		} catch (const std::exception& e) {
			return failed(e.what());
		} catch (...) {
			return failed("an unknown exception");
		}
		a_watch.Worked();
		return false;
	}

	// The messages a game can't miss one of and still agree with the session: its rules and numbering, and who holds which
	// items. One of these not taken in is had again by joining again, which sends the whole world. Any other is of the
	// moment, or said again, and only logged.
	constexpr bool Needed(Protocol::MessageType a_type)
	{
		using enum Protocol::MessageType;
		switch (a_type) {
		case kPluginTable:
		case kWelcome:
		case kSessionRules:
		case kRollLives:
		case kSessionWorld:
		case kWorldState:
		case kContainerChanged:
		case kRefPickedUp:
		case kStorageOwners:
		case kStorageEarlier:
		case kStorageContents:
		case kStorageCaughtUp:
		case kPileMarks:
		case kPileTotals:
		case kDropPlaced:
		case kDropGone:
		case kDropList:
			return true;
		default:
			return false;
		}
	}

	// What a needed message that failed asks for: joining again, or leaving when that did not help.
	class Rejoins
	{
	public:
		static constexpr auto HELPED_AFTER = std::chrono::minutes(2);  // no failure for this long after joining again: it helped

		// True: join again. False: it failed again so soon that joining again would only go round in circles.
		bool Again(Clock::time_point a_now)
		{
			const bool again = !last || a_now - *last >= HELPED_AFTER;
			last = a_now;
			return again;
		}

	private:
		std::optional<Clock::time_point> last;
	};
}
