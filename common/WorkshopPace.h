#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>

// The pace and the totals of a friend's requests in the shared workshop (Server.cpp's handleWorkshopRequest), kept free of the
// game so it can be tested (tests/WorkshopPaceTests.cpp, tests/ServerWorldTests.cpp).
//
// A friend's build costs the host nothing (the friend paid in their own workshop mode), and a scrap or a store takes the host's
// piece away for good: a game that sends requests by the hundred would fill the host's settlements with free pieces, or clear
// them. A player asks at a hand's pace (a click each, a scrap through the engine's own confirmation), so each kind of request
// goes at most at a pace no hand keeps up for long (a burst, then a steady rate), and a friend's builds and edits have a total
// at each settlement and in all over the server's run that a long evening of building doesn't reach. Past either, the server
// answers kOverBudget itself: the friend's game keeps its piece as its own (a build) or leaves the host's as it is (an edit).
namespace WorkshopPace
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	enum class Kind : std::uint8_t
	{
		kBuild,    // a build or a wire: a new piece
		kEdit,     // a scrap or a store: a piece taken away
		kMove,     // a move
		kSettler,  // a repair, or a job, a supply line or a move for a settler
	};

	[[nodiscard]] constexpr Kind KindOf(std::uint8_t a_op)
	{
		namespace Op = Protocol::WorkshopRequestOp;
		switch (a_op) {
		case Op::kBuild:
		case Op::kWire:
			return Kind::kBuild;
		case Op::kScrap:
		case Op::kStore:
			return Kind::kEdit;
		case Op::kMove:
			return Kind::kMove;
		default:
			return Kind::kSettler;
		}
	}

	struct Pace
	{
		std::uint32_t   burst = 0;   // at once
		Clock::duration every{};     // then one more each
	};

	// A builder placing fence pieces as fast as they can click makes 3 or 4 a second for a few seconds; a scrap or a store goes
	// through a confirmation each, a move through a grab and a drop, a settler's job through the settler's menu.
	[[nodiscard]] constexpr Pace PaceOf(Kind a_kind)
	{
		switch (a_kind) {
		case Kind::kBuild:
			return { 60, 250ms };
		case Kind::kEdit:
			return { 30, 500ms };
		case Kind::kMove:
			return { 30, 500ms };
		default:
			return { 20, 1s };
		}
	}

	// A friend's builds (and wires), and edits (scraps and stores), at one settlement and in all over the server's run. A big
	// settlement holds a few hundred to a thousand pieces when the engine's budget is full (the host's game refuses a build past
	// it too), and clearing one of its junk is a few hundred scraps.
	inline constexpr std::uint32_t MAX_BUILDS_AT = 4000;
	inline constexpr std::uint32_t MAX_BUILDS = 20000;
	inline constexpr std::uint32_t MAX_EDITS_AT = 2000;
	inline constexpr std::uint32_t MAX_EDITS = 8000;
	// Friends and settlements kept count of: a friend's totals by the identity their game says hello with (a reconnect doesn't
	// start them again), those quiet longest forgotten first.
	inline constexpr std::size_t MAX_ASKERS = 64;
	inline constexpr std::size_t MAX_BENCHES = 512;  // per friend

	enum class Over : std::uint8_t
	{
		kNone,
		kPace,        // faster than a hand asks
		kSettlement,  // past the friend's total at that settlement
		kRun,         // past the friend's total over the server's run
	};

	[[nodiscard]] constexpr const char* Name(Over a_over)
	{
		switch (a_over) {
		case Over::kPace:
			return "workshop requests faster than a player makes them";
		case Over::kSettlement:
			return "more workshop requests at one settlement than a player makes in a session";
		case Over::kRun:
			return "more workshop requests than a player makes in a session";
		default:
			return "none";
		}
	}

	class Book
	{
	public:
		// a_who's request of a_op at a_bench, at a_now: counted, or refused (and then not counted).
		Over Take(std::uint64_t a_who, std::uint8_t a_op, std::uint32_t a_bench, Clock::time_point a_now)
		{
			auto&      asker = Of(a_who, a_now);
			const auto kind = KindOf(a_op);
			const auto pace = PaceOf(kind);
			auto&      at = asker.paceAt[static_cast<std::size_t>(kind)];
			if (at > a_now && at - a_now > pace.every * (pace.burst - 1)) {
				return Over::kPace;
			}
			const bool build = kind == Kind::kBuild, edit = kind == Kind::kEdit;
			if (build || edit) {
				const auto total = build ? asker.builds : asker.edits;
				if (total >= (build ? MAX_BUILDS : MAX_EDITS)) {
					return Over::kRun;
				}
				const auto found = asker.benches.find(a_bench);
				const auto here = found != asker.benches.end() ? (build ? found->second.first : found->second.second) : 0u;
				if (here >= (build ? MAX_BUILDS_AT : MAX_EDITS_AT)) {
					return Over::kSettlement;
				}
				if (found == asker.benches.end() && asker.benches.size() >= MAX_BENCHES) {
					return Over::kRun;  // a settlement past the game's own count of them: no honest game asks there
				}
				auto& counts = asker.benches[a_bench];
				++(build ? counts.first : counts.second);
				++(build ? asker.builds : asker.edits);
			}
			at = (std::max)(at, a_now) + pace.every;
			return Over::kNone;
		}

		void Clear() { askers.clear(); }

		[[nodiscard]] std::size_t Askers() const { return askers.size(); }

	private:
		struct Asker
		{
			Clock::time_point                                                         paceAt[4]{};  // per Kind: when its pace is back to a full burst
			std::uint32_t                                                             builds = 0;
			std::uint32_t                                                             edits = 0;
			std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> benches;  // builds, edits at each workbench
			Clock::time_point                                                         seen{};
		};

		Asker& Of(std::uint64_t a_who, Clock::time_point a_now)
		{
			if (!askers.contains(a_who) && askers.size() >= MAX_ASKERS) {
				askers.erase(std::ranges::min_element(askers, {}, [](const auto& a_entry) { return a_entry.second.seen; }));
			}
			auto& asker = askers[a_who];
			asker.seen = a_now;
			return asker;
		}

		std::unordered_map<std::uint64_t, Asker> askers;
	};
}
