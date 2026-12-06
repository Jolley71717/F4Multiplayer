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

	// A friend's builds (and wires), and edits (scraps and stores), at one settlement and in all. A big settlement holds a few
	// hundred to a thousand pieces when the engine's budget is full (the host's game refuses a build past it too), and clearing
	// one of its junk is a few hundred scraps. Each total comes back over TOTAL_REFILL (all of it at once, then a share of it
	// at a steady pace, as the pace itself does), so a server that runs for days never stops an honest builder for good: a
	// modified game gets these at once and then at most this many each TOTAL_REFILL.
	inline constexpr std::uint32_t MAX_BUILDS_AT = 4000;
	inline constexpr std::uint32_t MAX_BUILDS = 20000;
	inline constexpr std::uint32_t MAX_EDITS_AT = 2000;
	inline constexpr std::uint32_t MAX_EDITS = 8000;
	inline constexpr auto          TOTAL_REFILL = std::chrono::hours{ 8 };
	// Friends and settlements kept count of: a friend's totals by the identity their game says hello with (a reconnect doesn't
	// start them again), those quiet longest forgotten first; a settlement whose totals have come back in full makes room.
	inline constexpr std::size_t MAX_ASKERS = 64;
	inline constexpr std::size_t MAX_BENCHES = 512;  // per friend

	enum class Over : std::uint8_t
	{
		kNone,
		kPace,        // faster than a hand asks
		kSettlement,  // past the friend's total at that settlement
		kRun,         // past the friend's total over all settlements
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

	// A budget of a_burst at once that comes back one each a_every (GCRA: a_at is when it is whole again).
	[[nodiscard]] constexpr bool Spent(Clock::time_point a_at, Clock::time_point a_now, std::uint32_t a_burst, Clock::duration a_every)
	{
		return a_at > a_now && a_at - a_now > a_every * (a_burst - 1);
	}

	inline void Use(Clock::time_point& a_at, Clock::time_point a_now, Clock::duration a_every)
	{
		a_at = (std::max)(a_at, a_now) + a_every;
	}

	[[nodiscard]] constexpr Clock::duration RefillEach(std::uint32_t a_total)
	{
		return std::chrono::duration_cast<Clock::duration>(TOTAL_REFILL) / a_total;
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
			if (Spent(at, a_now, pace.burst, pace.every)) {
				return Over::kPace;
			}
			const bool build = kind == Kind::kBuild, edit = kind == Kind::kEdit;
			if (build || edit) {
				const auto all = build ? MAX_BUILDS : MAX_EDITS;
				const auto here = build ? MAX_BUILDS_AT : MAX_EDITS_AT;
				auto&      total = build ? asker.builds : asker.edits;
				if (Spent(total, a_now, all, RefillEach(all))) {
					return Over::kRun;
				}
				const auto found = asker.benches.find(a_bench);
				const bool known = found != asker.benches.end();
				if (known && Spent(build ? found->second.first : found->second.second, a_now, here, RefillEach(here))) {
					return Over::kSettlement;
				}
				if (!known && asker.benches.size() >= MAX_BENCHES) {
					std::erase_if(asker.benches, [&](const auto& a_entry) { return a_entry.second.first <= a_now && a_entry.second.second <= a_now; });
					if (asker.benches.size() >= MAX_BENCHES) {
						return Over::kRun;  // a settlement past the game's own count of them: no honest game asks there
					}
				}
				auto& bench = asker.benches[a_bench];
				Use(build ? bench.first : bench.second, a_now, RefillEach(here));
				Use(total, a_now, RefillEach(all));
			}
			Use(at, a_now, pace.every);
			return Over::kNone;
		}

		void Clear() { askers.clear(); }

		[[nodiscard]] std::size_t Askers() const { return askers.size(); }

	private:
		struct Asker
		{
			Clock::time_point paceAt[4]{};  // per Kind: when its pace is back to a full burst
			Clock::time_point builds{};     // when their builds' total is whole again
			Clock::time_point edits{};
			std::unordered_map<std::uint32_t, std::pair<Clock::time_point, Clock::time_point>> benches;  // the same for builds and edits at each workbench
			Clock::time_point seen{};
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
