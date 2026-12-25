#pragma once

#include "Protocol.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

// The host's game, asked for what friends did at its settlements while the host was somewhere else (the server's half:
// common/WaitingBuilds.h; the friend's game's: WaitingOwn.h). Such a request has a number of the server's own (WAITING_SEQ and
// up) and comes again every few seconds until the host is there. No game code, so it can be tested
// (tests/WaitingServedTests.cpp).
namespace WaitingServed
{
	using Why = Protocol::WorkshopAnswer::Why;

	[[nodiscard]] constexpr bool Waited(const Protocol::WorkshopRequest& a_request)
	{
		return a_request.seq >= Protocol::WAITING_SEQ;
	}

	// Where the friend stood as they asked, by the server's note, if that was in the workbench's own cell (a_cell: an interior's,
	// 0 outside) or worldspace. By now they may be anywhere, or gone.
	[[nodiscard]] inline std::optional<std::array<float, 3>> AskedFrom(const Protocol::WorkshopRequest& a_request, std::uint32_t a_cell, std::uint32_t a_worldspace)
	{
		const bool there = a_cell != 0 ? a_request.askedCell == a_cell : a_request.askedCell == 0 && a_worldspace != 0 && a_request.askedWorldspace == a_worldspace;
		return there ? std::optional{ a_request.askedAt } : std::nullopt;
	}

	// The host's rule on edits was judged as the friend asked: turned off since, it undoes nothing.
	[[nodiscard]] constexpr bool MayEdit(const Protocol::WorkshopRequest& a_request, bool a_allowedNow)
	{
		return a_allowedNow || Waited(a_request);
	}

	// What the log says of a request that comes again and again: each refusal once in a row.
	class Refusals
	{
	public:
		static constexpr std::size_t MAX_KEPT = 4096;  // the server keeps no more than about this many

		[[nodiscard]] bool Said(const Protocol::WorkshopRequest& a_request, Why a_why) const
		{
			const auto it = said.find(a_request.seq);
			return Waited(a_request) && it != said.end() && it->second == a_why;
		}

		void Note(const Protocol::WorkshopRequest& a_request, Why a_why)
		{
			if (!Waited(a_request)) {
				return;
			}
			if (a_why == Why::kApplied) {
				said.erase(a_request.seq);
				return;
			}
			if (said.size() >= MAX_KEPT && !said.contains(a_request.seq)) {
				said.erase(said.begin());  // the oldest number
			}
			said.insert_or_assign(a_request.seq, a_why);
		}

		void Clear() { said.clear(); }

	private:
		std::map<std::uint32_t, Why> said;
	};

	// What friends built here while the host was away, said to the host once the last of it stands: one line for each friend, not
	// one for each wall.
	class Built
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr auto QUIET = std::chrono::seconds(8);  // past WaitingBuilds::PROBE: one that isn't loaded yet doesn't split it

		struct Line
		{
			std::uint32_t player = 0;
			std::size_t   pieces = 0;
		};

		// A request was done (kApplied), a_piece made or taken away: a build another friend scrapped is made and scrapped at once.
		void Done(const Protocol::WorkshopRequest& a_request, std::uint32_t a_piece, Clock::time_point a_now)
		{
			if (!Waited(a_request)) {
				return;
			}
			if (a_request.op == Protocol::WorkshopRequestOp::kBuild) {
				if (a_piece != 0) {
					pieces[a_request.playerId].insert(a_piece);
					last = a_now;
				}
			} else if (a_request.op == Protocol::WorkshopRequestOp::kScrap || a_request.op == Protocol::WorkshopRequestOp::kStore) {
				for (auto& [player, theirs] : pieces) {
					theirs.erase(a_piece);
				}
			}
		}

		[[nodiscard]] std::vector<Line> Say(Clock::time_point a_now)
		{
			std::vector<Line> out;
			if (pieces.empty() || a_now - last < QUIET) {
				return out;
			}
			for (const auto& [player, theirs] : pieces) {
				if (!theirs.empty()) {
					out.push_back({ player, theirs.size() });
				}
			}
			pieces.clear();
			return out;
		}

		void Clear() { pieces.clear(); }

	private:
		std::map<std::uint32_t, std::set<std::uint32_t>> pieces;  // by who built them
		Clock::time_point                                last{};
	};
}
