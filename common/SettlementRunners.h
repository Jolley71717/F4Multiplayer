#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

// Whose game runs each settlement: the one whose pieces everybody sees there (docs/DESIGN.md, "A friend's settlement").
//
// The host's settlements are the host's, as ever. One the host doesn't own and a friend does is run by that friend: their
// game shares what they built there before the session, and any other player who owns it too has their own put away. Every
// game tells which workbenches its player owns (Protocol::OwnSettlements), the server alone decides (Book), and tells
// everyone the settlements a friend runs (Protocol::SettlementRunners; Table). No game guesses.
//
// - The host runs what it owns. Among friends, the one who runs it goes on; else the one who told of settlements first.
// - A settlement has one player's pieces from the session's side: at each change, everybody's own but the new runner's leave the
//   session (WorkshopStore::TakeOut), as each of those players' games forgets its own there.
// - A settlement nobody runs yet gets its runner at once, unless a friend is to run it and another player's pieces stand there:
//   that, and every change of one somebody runs, waits until no player stands there, as the pieces would go from under them.
//   So a host who becomes the owner with a friend's settlement around them stays a guest there until everyone has left it.
// - A settlement a friend comes to own during the session, and nobody runs, waits HOST_SAYS for the host's game to say whether it
//   is the host's too: a quest they share gives it to both, and whose game tells of it first is chance (#1548).
// - The host as a settlement's first runner is no change to any game: nothing is taken out and nobody is told.
// - Those friends run are kept with the session (SessionFile, layout 64): carried on, they are no first naming.
// - A settlement stays in a game's list while its player is far from it: the engine takes the cell from a reference in an
//   unloaded one, so a place can go missing, and the list is never told shorter for that (Reporter).
// - A runner who left the session, or lost the settlement, stays named until somebody else is to run it: their pieces stand.
// - With a host's game expected (not a dedicated server), nothing is decided before it has said what its player owns, or
//   while it is away: a friend would be given what is the host's.
//
// Kept free of the game and the network so it can be tested: tests/SettlementRunnersTests.cpp.
namespace SettlementRunners
{
	inline constexpr std::size_t MAX_BENCHES = Protocol::MAX_SETTLEMENT_RUNNERS;

	// How far from its workbench a player still stands at the settlement (units), in the same interior cell or worldspace: as
	// far as a build there is taken from (RemoteEdits::EDITOR_REACH).
	inline constexpr float REACH = 16384.0f;

	using Clock = std::chrono::steady_clock;

	// How long a friend's newly won settlement waits for the host's word: each game looks at what it owns every 5 s, and a shared
	// quest's stage takes a moment to reach the other (4 s apart in the log of #1548).
	inline constexpr auto HOST_SAYS = std::chrono::seconds(20);

	// A settlement's runner changed: from another player (0: nobody ran it).
	struct Change
	{
		std::uint32_t bench = 0;
		std::uint32_t from = 0;
		std::uint32_t to = 0;

		bool operator==(const Change&) const = default;
	};

	// Whether a player's word on what is the settlement's own (its settlers) counts: its runner's, or with nobody named the host's
	// own game's (a_local).
	[[nodiscard]] constexpr bool Speaks(std::uint32_t a_runner, std::uint32_t a_player, bool a_local)
	{
		return a_runner != 0 ? a_runner == a_player : a_local;
	}

	// The server's.
	class Book
	{
	public:
		// Every settlement the player owns now, in place of what they told before.
		void Report(std::uint32_t a_player, const std::vector<Protocol::OwnSettlement>& a_owned, Clock::time_point a_now = {})
		{
			auto [it, fresh] = owners.try_emplace(a_player);
			if (fresh) {
				it->second.order = ++orders;
			}
			const auto before = std::exchange(it->second.benches, {});
			for (const auto& one : a_owned) {
				if (!fresh && !before.contains(one.bench)) {
					wonAt.try_emplace(one.bench, a_now);  // (what a player's game tells first is what they came with)
				}
				it->second.benches.insert(one.bench);
				if (const auto run = runners.find(one.bench); run != runners.end()) {
					run->second.at = one;
				}
				places[one.bench] = one;
			}
			Trim();
		}

		void Left(std::uint32_t a_player)
		{
			owners.erase(a_player);
			Trim();
		}

		[[nodiscard]] bool Heard(std::uint32_t a_player) const { return owners.contains(a_player); }

		// Who runs what from now on. a_hosted: this session has a host's game (a dedicated server has none); a_host: its player
		// while it is in the session (0: not now). a_stands: whether any player is at the place (or may be). a_others: whether the
		// session has pieces at the workbench that anyone but the player built. What changed.
		template <class Stands, class Others>
		std::vector<Change> Decide(bool a_hosted, std::uint32_t a_host, Stands&& a_stands, Others&& a_others, Clock::time_point a_now = {})
		{
			std::vector<Change> out;
			if (a_hosted && (a_host == 0 || !Heard(a_host))) {
				return out;
			}
			host = a_host;
			for (const auto& [bench, at] : places) {
				const auto run = runners.find(bench);
				const auto now = run != runners.end() ? run->second.player : 0;
				const auto next = Next(bench, now);
				if (next == now || next == 0) {
					continue;
				}
				if (const auto won = wonAt.find(bench); a_hosted && now == 0 && next != host && won != wonAt.end() && a_now - won->second < HOST_SAYS) {
					continue;
				}
				if (now == 0 && runners.size() >= MAX_BENCHES) {
					continue;
				}
				if ((now != 0 || (next != host && a_others(bench, next))) && a_stands(at)) {
					continue;
				}
				runners[bench] = { next, at };
				out.push_back({ bench, now, next });
			}
			return out;
		}

		[[nodiscard]] std::uint32_t Of(std::uint32_t a_bench) const
		{
			const auto it = runners.find(a_bench);
			return it != runners.end() ? it->second.player : 0;
		}

		// Whether a change takes the pieces of everybody but the new runner out: all but the host as a settlement's first.
		[[nodiscard]] bool TakesOut(const Change& a_change) const { return a_change.from != 0 || a_change.to != host; }

		// The friends' settlements a kept session had (Message's). a_host: the host's player as the session knows them, 0 for none
		// or a new one. What it says they run is left out: the host's are in no list, so their game would hear of a change.
		void Restore(const std::vector<Protocol::SettlementRunner>& a_kept, std::uint32_t a_host)
		{
			for (const auto& one : a_kept) {
				if (one.player != a_host && runners.size() < MAX_BENCHES) {
					runners[one.bench] = { one.player, {} };  // (its place comes with the first game that owns it)
				}
			}
		}

		void Clear() { *this = {}; }

		// What everyone is told, and what is kept with the session: the settlements run by anyone but the host.
		[[nodiscard]] Protocol::SettlementRunners Message() const
		{
			Protocol::SettlementRunners out;
			for (const auto& [bench, run] : runners) {
				if (run.player != host) {
					out.runners.push_back({ bench, run.player });
				}
			}
			return out;
		}

	private:
		struct Owner
		{
			std::uint64_t           order = 0;  // who told first
			std::set<std::uint32_t> benches;
		};
		struct Run
		{
			std::uint32_t           player = 0;
			Protocol::OwnSettlement at;
		};

		// Who is to run it: 0 for "as it is".
		[[nodiscard]] std::uint32_t Next(std::uint32_t a_bench, std::uint32_t a_now) const
		{
			const auto owns = [&](std::uint32_t a_player) {
				const auto it = owners.find(a_player);
				return it != owners.end() && it->second.benches.contains(a_bench);
			};
			if (host != 0 && owns(host)) {
				return host;
			}
			if (a_now != 0 && owns(a_now)) {
				return a_now;
			}
			std::uint32_t first = 0;
			std::uint64_t order = 0;
			for (const auto& [player, owner] : owners) {
				if (owner.benches.contains(a_bench) && (first == 0 || owner.order < order)) {
					first = player;
					order = owner.order;
				}
			}
			return first;
		}

		// A place nobody owns any more needs no looking at.
		void Trim()
		{
			std::erase_if(places, [&](const auto& a_entry) {
				return std::ranges::none_of(owners, [&](const auto& a_owner) { return a_owner.second.benches.contains(a_entry.first); });
			});
			std::erase_if(wonAt, [&](const auto& a_entry) { return !places.contains(a_entry.first); });
		}

		std::map<std::uint32_t, Owner>                   owners;  // by player
		std::map<std::uint32_t, Protocol::OwnSettlement> places;  // where each owned settlement's workbench stands
		std::map<std::uint32_t, Clock::time_point>       wonAt;   // those somebody came to own during the session: since when
		std::map<std::uint32_t, Run>                     runners;
		std::uint64_t                                    orders = 0;
		std::uint32_t                                    host = 0;  // the host's player, once it was in the session
	};

	// Whether a player's move or scrap of a piece the settlement came with is made in every world, wherever they stood: from the
	// host's game always, and at a settlement a friend runs (a_runner, 0 for none) from theirs too.
	[[nodiscard]] constexpr bool HasLastWord(std::uint32_t a_player, std::uint32_t a_host, std::uint32_t a_runner)
	{
		return a_player != 0 && (a_player == a_host || a_player == a_runner);
	}

	// Every game's: the settlements friends run, as the server said.
	class Table
	{
	public:
		// The workbenches whose runner is another now.
		std::vector<std::uint32_t> Take(const Protocol::SettlementRunners& a_msg)
		{
			std::map<std::uint32_t, std::uint32_t> now;
			for (const auto& one : a_msg.runners) {
				now[one.bench] = one.player;
			}
			std::vector<std::uint32_t> changed;
			for (const auto& [bench, player] : now) {
				if (Of(bench) != player) {
					changed.push_back(bench);
				}
			}
			for (const auto& [bench, player] : runners) {
				if (!now.contains(bench)) {
					changed.push_back(bench);
				}
			}
			runners = std::move(now);
			std::ranges::sort(changed);
			return changed;
		}

		// Whose game runs it: 0 for none but the host's, if anybody's.
		[[nodiscard]] std::uint32_t Of(std::uint32_t a_bench) const
		{
			const auto it = runners.find(a_bench);
			return it != runners.end() ? it->second : 0;
		}

		[[nodiscard]] bool RunsAny(std::uint32_t a_player) const
		{
			return a_player != 0 && std::ranges::any_of(runners, [&](const auto& a_entry) { return a_entry.second == a_player; });
		}

		// The settlements that a friend other than the player runs, ascending.
		[[nodiscard]] std::vector<std::uint32_t> OfOthers(std::uint32_t a_player) const
		{
			std::vector<std::uint32_t> out;
			for (const auto& [bench, player] : runners) {
				if (player != a_player) {
					out.push_back(bench);
				}
			}
			return out;
		}

		void                      Clear() { runners.clear(); }
		[[nodiscard]] std::size_t Size() const { return runners.size(); }

	private:
		std::map<std::uint32_t, std::uint32_t> runners;
	};

	// Whether our game tells the others of what our player built at a workbench before the session. a_runner: who runs it by the
	// server's table (0: no friend does); a_generally: whether our game tells of such pieces at all (BuiltWalk::Shares).
	[[nodiscard]] constexpr bool SharesOlder(std::uint32_t a_runner, std::uint32_t a_us, bool a_generally)
	{
		return a_runner != 0 ? a_runner == a_us : a_generally;
	}

	// A game's: what it told, so only a change is told, and once after each welcome and load even if its player owns none (the
	// server waits for the host's word).
	//
	// A settlement owned whose place can't be read is told where it last stood. It was left out once, which told the server that
	// its player had lost it each time they travelled away, and a friend who owned it too could be made its runner. One whose
	// place was never read holds the list back for HOLD at most: a settlement won or lost meanwhile is told that much later, and
	// then the rest is told without it (Unplaced says which), until its place is read.
	class Reporter
	{
	public:
		static constexpr auto HOLD = std::chrono::seconds(30);

		// a_owned: every settlement its player owns now, one with neither cell nor worldspace if its place can't be read.
		[[nodiscard]] std::optional<Protocol::OwnSettlements> Round(std::vector<Protocol::OwnSettlement> a_owned, Clock::time_point a_now = {})
		{
			unplaced.clear();
			for (auto& one : a_owned) {
				if (one.Valid()) {
					places[one.bench] = one;
				} else if (const auto last = places.find(one.bench); last != places.end()) {
					one = last->second;
				} else if (Protocol::IsShareableRef(one.bench)) {
					unplaced.push_back(one.bench);
				}
			}
			if (unplaced.empty()) {
				heldSince.reset();
			} else {
				if (!heldSince) {
					heldSince = a_now;
				}
				if (a_now - *heldSince < HOLD) {
					return std::nullopt;
				}
			}
			std::erase_if(a_owned, [](const auto& a_one) { return !a_one.Valid(); });
			std::ranges::sort(a_owned, {}, &Protocol::OwnSettlement::bench);
			const auto twice = std::ranges::unique(a_owned, {}, &Protocol::OwnSettlement::bench);
			a_owned.erase(twice.begin(), twice.end());
			if (a_owned.size() > Protocol::MAX_HOST_SETTLEMENTS) {
				a_owned.resize(Protocol::MAX_HOST_SETTLEMENTS);
			}
			// (Where a workbench stands is the plugins': only which are owned makes it news.)
			if (sent && std::ranges::equal(*sent, a_owned, {}, {}, &Protocol::OwnSettlement::bench)) {
				return std::nullopt;
			}
			sent.emplace();
			for (const auto& one : a_owned) {
				sent->push_back(one.bench);
			}
			return Protocol::OwnSettlements{ std::move(a_owned) };
		}

		// The workbenches the last round could give no place, this one's or an earlier one's.
		[[nodiscard]] const std::vector<std::uint32_t>& Unplaced() const { return unplaced; }

		// A load or a welcome: told again. The places stay: a workbench is a plugin's own reference, the plugins are the same until
		// the game is closed, and none is ever moved.
		void Forget()
		{
			sent.reset();
			heldSince.reset();
		}

	private:
		std::optional<std::vector<std::uint32_t>>        sent;
		std::map<std::uint32_t, Protocol::OwnSettlement> places;     // where each owned workbench was last read to stand
		std::vector<std::uint32_t>                       unplaced;
		std::optional<Clock::time_point>                 heldSince;  // the list has been held back since then
	};
}
