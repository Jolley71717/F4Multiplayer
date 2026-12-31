#pragma once

#include "Protocol.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

// Which of the session's numbered container changes our world has, and the order they go into it in.
// The server numbers every change and sends it live to everyone (the sender too); a player who joins,
// reconnects or loads a save asks for the changes from the first number its world lacks and gets them
// in a WorldState. Live changes can arrive ahead of that reply (made while the save loaded), and a
// world can be ahead of the server (the host's game stopped before writing its last changes to the
// session file). Kept free of the game so it can be tested; WorldSync puts what is ready into the world.
namespace ContainerLedger
{
	using Clock = std::chrono::steady_clock;

	// A change ready to go into the world, in session order.
	struct Ready
	{
		Protocol::IndexedContainerChange change;
		bool                             catchUp = false;  // it first came in a WorldState, not live
	};

	// The numbering: what is in, and what came early and waits for the changes before it.
	class Ledger
	{
	public:
		// Changes that wait for an earlier one, at most. Past it the newest is let go: the server is asked
		// for it again once the gap before it has filled. The first missing number moves on its own only
		// when the gap is skipped (SKIP_AFTER).
		static constexpr std::size_t MAX_AHEAD = 8192;
		// How long a gap may stay open with nothing arriving before the server is asked again (a request it
		// refused, its budget being spent, is what this covers): 15 s, 30 s, then every 60 s.
		static constexpr std::array<Clock::duration, 3> ASK_AGAIN{ std::chrono::seconds{ 15 }, std::chrono::seconds{ 30 }, std::chrono::seconds{ 60 } };
		// Asked this many times for the same first missing change and it never came (the server never
		// answered, or answered without it), the gap is skipped when the next ask is due instead: its
		// numbers are given up, and what waited behind it goes in. About four minutes (15+30+60+60+60 s).
		static constexpr std::uint32_t SKIP_AFTER = 5;

		struct Counts
		{
			std::uint32_t duplicates = 0;    // a change we had already, or had waiting
			std::uint32_t gaps = 0;          // times changes started waiting for an earlier one
			std::uint32_t droppedAhead = 0;  // waiting changes let go at MAX_AHEAD (asked for again later)
			std::uint32_t asked = 0;         // times the server was asked again for a gap
			std::uint32_t rewinds = 0;       // times the server's log turned out shorter than our world's
			std::uint32_t lost = 0;          // changes those rewinds counted again from
			std::uint32_t strays = 0;        // waiting changes numbered past the end of the server's log, let go
			std::uint32_t skips = 0;         // gaps skipped after SKIP_AFTER asks
			std::uint32_t skipped = 0;       // the numbers those skips gave up
		};

		// The first change our world lacks.
		[[nodiscard]] std::uint32_t Next() const { return next; }
		// Changes waiting for an earlier one.
		[[nodiscard]] std::size_t   Waiting() const { return ahead.size(); }
		// We asked the server for changes (a hello's, a load's, a gap's) and no answer has come yet.
		[[nodiscard]] bool          Asking() const { return requested.has_value(); }
		[[nodiscard]] const Counts& Stats() const { return counts; }

		// Our world has every change before a_next and nothing after (a new session, a save's record).
		void Restart(std::uint32_t a_next)
		{
			next = a_next;
			ahead.clear();
			requested.reset();
			tries = 0;
			stuck = 0;
		}

		// A numbered change reached us. Returns what can go into the world now, in order (it, and those that
		// waited for it), or nothing.
		std::vector<Ready> Offer(const Protocol::IndexedContainerChange& a_change, bool a_catchUp, Clock::time_point a_now)
		{
			std::vector<Ready> ready;
			const auto         index = a_change.index;
			if (index < next || ahead.contains(index)) {
				++counts.duplicates;
				return ready;
			}
			if (index > next) {
				if (ahead.empty()) {
					quietSince = a_now;
					tries = 0;
					++counts.gaps;
				}
				if (ahead.size() >= MAX_AHEAD) {
					++counts.droppedAhead;
					const auto newest = std::prev(ahead.end());
					if (newest->first < index) {
						return ready;
					}
					ahead.erase(newest);
				}
				ahead.emplace(index, Ready{ a_change, a_catchUp });
				return ready;
			}
			ready.push_back({ a_change, a_catchUp });
			++next;
			Release(ready, a_now);
			return ready;
		}

		// We asked the server for every change from a_from (Hello, or RequestWorldState).
		void OnRequest(std::uint32_t a_from, Clock::time_point a_now)
		{
			requested = a_from;
			quietSince = a_now;
		}

		// A WorldState came, whose container changes start at a_firstIndex (a_count of them). Called before
		// they are offered. The first one after our request answers it: when it starts below what we asked
		// for and has nothing, the server's log is shorter than our world's (the host's game stopped without
		// writing its last changes to the session file; it writes every 15 s). Its next change takes the
		// first number it lacks, so ours counts from there; what our world got of the lost ones stays in it.
		// Only a request we sent can do that: a WorldState nobody asked for never moves the count back.
		// When it starts where we asked with less than a full chunk, the server's log ends after its last
		// change (it numbers a change as it logs it, and sends what it numbered after this behind it): changes
		// waiting with numbers from there on were never numbered by this server (they came from somewhere
		// else, like the fuzz command, or from a log it no longer has), and nothing would ever fill the gap
		// before them. They are let go (strays).
		// Returns how many numbers were counted again (0: none).
		std::uint32_t OnChunk(std::uint32_t a_firstIndex, std::size_t a_count, Clock::time_point a_now)
		{
			quietSince = a_now;
			const auto asked = std::exchange(requested, std::nullopt);
			if (!asked || a_firstIndex > *asked) {
				return 0;
			}
			if (a_firstIndex == *asked) {
				if (a_count < Protocol::WORLD_STATE_CHUNK) {
					const auto stray = ahead.lower_bound(a_firstIndex + static_cast<std::uint32_t>(a_count));
					counts.strays += static_cast<std::uint32_t>(std::distance(stray, ahead.end()));
					ahead.erase(stray, ahead.end());
					if (ahead.empty()) {
						tries = 0;
						stuck = 0;
					}
				}
				return 0;
			}
			if (a_count != 0) {
				return 0;
			}
			const auto lost = *asked - a_firstIndex;
			next = a_firstIndex;
			ahead.clear();
			tries = 0;
			stuck = 0;
			++counts.rewinds;
			counts.lost += lost;
			return lost;
		}

		// Whether to ask the server again now: a gap has stayed open with nothing arriving.
		bool Due(Clock::time_point a_now)
		{
			if (!Quiet(a_now)) {
				return false;
			}
			++tries;
			++stuck;
			++counts.asked;
			quietSince = a_now;
			return true;
		}

		// A gap asked for SKIP_AFTER times, due to be asked for again: it is given up instead. Our count moves
		// to the first waiting change, which goes in with the ones right behind it (returned, in order). The
		// changes the gap stood for never reach our world; were they the server's, a later catch-up (a load,
		// a rejoin) brings them no more either, as our world counts them in. Nothing otherwise.
		std::vector<Ready> Skip(Clock::time_point a_now)
		{
			std::vector<Ready> ready;
			if (stuck < SKIP_AFTER || !Quiet(a_now)) {
				return ready;
			}
			const auto first = ahead.begin()->first;
			++counts.skips;
			counts.skipped += first - next;
			next = first;
			Release(ready, a_now);
			return ready;
		}

	private:
		// A gap stayed open with nothing arriving for as long as it may before the next ask.
		[[nodiscard]] bool Quiet(Clock::time_point a_now) const
		{
			const auto wait = ASK_AGAIN[(std::min)(static_cast<std::size_t>(tries), ASK_AGAIN.size() - 1)];
			return !ahead.empty() && a_now - quietSince >= wait;
		}

		// Our count has moved to next: the waiting changes from there on, as far as they run unbroken, go in.
		void Release(std::vector<Ready>& a_ready, Clock::time_point a_now)
		{
			for (auto it = ahead.begin(); it != ahead.end() && it->first == next; it = ahead.erase(it)) {
				a_ready.push_back(std::move(it->second));
				++next;
			}
			quietSince = a_now;
			stuck = 0;
			if (ahead.empty()) {
				tries = 0;
			}
		}

		std::uint32_t                   next = 0;
		std::map<std::uint32_t, Ready>  ahead;
		std::optional<std::uint32_t>    requested;
		Clock::time_point               quietSince{};  // the last change that went in, chunk or request, or when the gap opened
		std::uint32_t                   tries = 0;     // times asked again for this gap
		std::uint32_t                   stuck = 0;     // times asked again since our count last moved
		Counts                          counts;
	};

	// The duplication loop that is still open: our own deposit skipped in a catch-up (the save we loaded
	// is from before it, so the item is back in our inventory), then another player taking the same item
	// out of the same container (so they have it too). Counted so a soak measures it.
	class DupWatch
	{
	public:
		static constexpr std::size_t MAX_REMEMBERED = 4096;

		void OwnSkipped(const Protocol::ContainerChange& a_change)
		{
			if (a_change.count > 0 && deposits.size() < MAX_REMEMBERED) {
				deposits.insert({ a_change.container, a_change.item });
			}
		}

		// Another player's change. True when it takes what our skipped deposit put in.
		bool Foreign(const Protocol::ContainerChange& a_change)
		{
			if (a_change.count >= 0 || !deposits.erase({ a_change.container, a_change.item })) {
				return false;
			}
			++count;
			return true;
		}

		void Clear() { deposits.clear(); }

		[[nodiscard]] std::uint32_t Count() const { return count; }

	private:
		std::set<std::pair<std::uint32_t, std::uint32_t>> deposits;  // container, item
		std::uint32_t                                     count = 0;
	};

	// ---- a friend's change and ours in the same moment ------------------------------------------------------

	// One of our own moves at an ordinary container (no game keeps it) not yet back numbered (Receiver::Ahead). Changes come
	// in session order, our own with them, so the session numbers it after any friend's change that comes now; but our world
	// has it already, made as if it came first.
	struct OwnAhead
	{
		std::int32_t count = 0;  // as reported (< 0: a take)
		std::int64_t back = 0;   // of a take: what of it went back out of our player's inventory since (FriendBeforeOurs)
		bool         player = true;  // false: a take our game made to put a reordered take right, or our companion's: nothing of it in our player's inventory
	};

	struct Reordered
	{
		std::int64_t              copy = 0;  // what our copy should hold of the item, the friend's change in
		std::vector<std::int64_t> backs;     // each of our moves' back from here, in a_ahead's order (a put's 0)
	};

	// A friend's numbered change of a_count (< 0: a take) at an ordinary container our copy holds a_have of the item in, while
	// our own moves of it there (a_ahead, oldest first) are numbered after it. It goes in as the session orders it, so every
	// copy ends the same and no item is had twice: the friend's change acts on what the container held at its number (what
	// our copy holds less our moves), and then our moves are as they would have been after it. A take of ours that finds
	// less left than it got (both players took the last one, each from their own copy, within a round trip) was short: the
	// difference goes back out of our player's inventory (the friend has it). A friend's put that comes before a short take
	// of ours fills it again, into our player's inventory rather than the container. Our puts always go in whole.
	inline Reordered FriendBeforeOurs(std::int64_t a_have, std::int32_t a_count, std::span<const OwnAhead> a_ahead)
	{
		std::int64_t at = a_have;  // what the container held before our moves, the session's changes so far in
		for (const auto& move : a_ahead) {
			at -= move.count < 0 ? move.count + move.back : move.count;
		}
		at = (std::max)(std::int64_t{ 0 }, at);
		at = a_count < 0 ? at - (std::min)(-static_cast<std::int64_t>(a_count), at) : at + a_count;
		Reordered out;
		out.backs.reserve(a_ahead.size());
		for (const auto& move : a_ahead) {
			if (move.count >= 0) {
				at += move.count;
				out.backs.push_back(0);
				continue;
			}
			const auto wanted = -static_cast<std::int64_t>(move.count);
			const auto got = (std::min)(wanted, at);
			at -= got;
			out.backs.push_back(wanted - got);
		}
		out.copy = at;
		return out;
	}

	// The receiving end, as WorldSync runs it: which session our world belongs to, which player IDs are
	// ours in it, and what of the changes that come goes into the world. Our own changes never go in: made
	// in the world we have, they are in it; made before the save we loaded, that save is from before them,
	// and replaying them would take loot from the container that isn't in our inventory any more (or put
	// in a second copy of what we put in). Those are counted (OwnSkipped, DupRisk). Everything else goes
	// to a_apply, in session order.
	class Receiver
	{
	public:
		using Apply = std::function<void(const Protocol::IndexedContainerChange&)>;
		// One of our own changes, next in order (none goes to Apply). a_lacking: our world lacks it (made before the save we
		// loaded, or in a world we no longer have), as OwnSkipped counts.
		using Own = std::function<void(const Protocol::IndexedContainerChange&, bool a_lacking)>;

		// Our reports remembered until they come back numbered, at most. Past it the oldest is forgotten
		// (its echo is then judged by how it came: see Deliver).
		static constexpr std::size_t MAX_REPORTS = 4096;

		// The server welcomed us. True when it is another session than our world's: none of its changes
		// are in our world yet.
		bool OnWelcome(std::uint64_t a_session, std::uint32_t a_localId)
		{
			const bool fresh = a_session != session;
			if (fresh) {
				session = a_session;
				ledger.Restart(0);
				ownIds.clear();
				dups.Clear();
				reports.clear();
			}
			ownIds.insert(a_localId);
			return fresh;
		}

		// A save's record was read (or the save has none: session 0). The world is another one from here
		// on: what we reported before it isn't in it, unless the save was made after it.
		void Load(std::uint64_t a_session, std::uint32_t a_next)
		{
			session = a_session;
			ledger.Restart(a_next);
			++world;
		}

		// We reported one of our own moves. It comes back numbered (live, or in a catch-up when our world
		// lacks its number), maybe after a load: a move made in the frame before one goes out ahead of the
		// load's request (WorldSync::FlushLoot), and its echo can arrive after the load either way.
		// a_player false: not a move of our player's (OwnAhead::player).
		void Reported(const Protocol::ContainerChange& a_change, bool a_player = true)
		{
			if (reports.size() >= MAX_REPORTS) {
				reports.pop_front();
			}
			reports.push_back({ a_change, world, 0, a_player });
			anyUnsent = true;
		}

		// We say hello on a new connection: what we sent on the last one is no longer on its way. The server read it (and
		// numbered it, summed it or refused it) or it was lost. What waits to be sent still does.
		void OnHello()
		{
			sent = 0;
			for (auto& report : reports) {
				if (report.sent != UNSENT) {
					report.sent = SETTLED;
				}
			}
		}

		// A container change of ours goes to the server now. The server counts them as it reads them, from our hello on
		// (Protocol::BuiltContents::heard).
		void Sent(const Protocol::ContainerChange& a_change)
		{
			++sent;
			if (const auto it = std::ranges::find_if(reports, [&](const Report& a_report) { return a_report.sent == UNSENT && a_report.change == a_change; }); it != reports.end()) {
				it->sent = sent;
			}
		}

		// Whether a report of ours has yet to be sent, or to be known dropped (AllSent).
		[[nodiscard]] bool AnyUnsent() const { return anyUnsent; }

		// Everything of ours that waited has been sent: a report still unsent was let go on the way (the link was down too
		// long, another server was chosen) and never goes. Returns those at pieces our player built, made in the world we have.
		std::vector<Protocol::ContainerChange> AllSent()
		{
			std::vector<Protocol::ContainerChange> dropped;
			if (!std::exchange(anyUnsent, false)) {
				return dropped;
			}
			for (auto& report : reports) {
				if (report.sent == UNSENT) {
					report.sent = SETTLED;
					if (AtOurPiece(report)) {
						dropped.push_back(report.change);
					}
				}
			}
			return dropped;
		}

		// A report of ours the server refused (it was never numbered): forgotten. True when it was made in the world we have now.
		bool Unreport(const Protocol::ContainerChange& a_change)
		{
			const auto it = std::ranges::find(reports, a_change, &Report::change);
			if (it == reports.end()) {
				return false;
			}
			const bool ours = it->world == world;
			reports.erase(it);
			return ours;
		}

		// After a load while connected: a save from no session (made alone, or another character's) or
		// from another one takes the session we are in, from its first change, so the saves made from it
		// on carry a record. True when it did (none of the session's changes are in that world).
		bool Adopt(std::uint64_t a_session, std::uint32_t a_localId)
		{
			ownIds.insert(a_localId);
			if (a_session == 0 || a_session == session) {
				return false;
			}
			session = a_session;
			ledger.Restart(0);
			dups.Clear();
			return true;
		}

		// What to ask the server for: everything our world lacks. Counts as asked. a_reason: WorldRequest::kHello, kLoad or kGap.
		Protocol::WorldRequest Request(Clock::time_point a_now, std::uint8_t a_reason = Protocol::WorldRequest::kHello)
		{
			ledger.OnRequest(ledger.Next(), a_now);
			return { session, ledger.Next(), a_reason };
		}

		// What our world has, without asking (for the save's record).
		[[nodiscard]] Protocol::WorldRequest Point() const { return { session, ledger.Next() }; }

		void Live(const Protocol::IndexedContainerChange& a_change, Clock::time_point a_now, const Apply& a_apply, const Own& a_own = {})
		{
			for (const auto& ready : ledger.Offer(a_change, false, a_now)) {
				Deliver(ready, a_apply, a_own);
			}
		}

		// One WorldState's container changes. Returns how many numbers the server's log lost (see
		// Ledger::OnChunk); our count then starts again at a_firstIndex.
		std::uint32_t CatchUp(std::uint32_t a_firstIndex, const std::vector<Protocol::IndexedContainerChange>& a_changes, Clock::time_point a_now, const Apply& a_apply,
			const Own& a_own = {})
		{
			const auto lost = ledger.OnChunk(a_firstIndex, a_changes.size(), a_now);
			for (const auto& change : a_changes) {
				for (const auto& ready : ledger.Offer(change, true, a_now)) {
					Deliver(ready, a_apply, a_own);
				}
			}
			return lost;
		}

		// Whether to ask the server again now (see Ledger::Due); then send Request. A gap asked for
		// Ledger::SKIP_AFTER times is skipped instead (Ledger::Skip): what waited behind it goes to a_apply.
		bool Due(Clock::time_point a_now, const Apply& a_apply, const Own& a_own = {})
		{
			for (const auto& ready : ledger.Skip(a_now)) {
				Deliver(ready, a_apply, a_own);
			}
			return ledger.Due(a_now);
		}

		[[nodiscard]] std::uint64_t  SessionId() const { return session; }
		[[nodiscard]] bool           Ours(std::uint32_t a_playerId) const { return ownIds.contains(a_playerId); }
		[[nodiscard]] const Ledger&  Numbers() const { return ledger; }
		[[nodiscard]] std::uint32_t  OwnSkipped() const { return ownSkipped; }
		[[nodiscard]] std::uint32_t  DupRisk() const { return dups.Count(); }

		// Our moves at a_container of a_item that haven't come back numbered, made in the world we have, oldest first
		// (FriendBeforeOurs).
		[[nodiscard]] std::vector<OwnAhead> Ahead(std::uint32_t a_container, std::uint32_t a_item) const
		{
			std::vector<OwnAhead> out;
			for (const auto& report : reports) {
				if (Matches(report, a_container, a_item)) {
					out.push_back({ report.change.count, report.back, report.player });
				}
			}
			return out;
		}

		// Our moves at a_ref, a piece our player built, made in the world we have, that the server hadn't read when it had
		// read a_heard container changes of ours on this connection: still to be sent, or on their way. (One it had read is in
		// what it says the piece holds, numbered or summed, or was refused.)
		[[nodiscard]] std::vector<Protocol::ContainerChange> UnheardAt(std::uint32_t a_ref, std::uint32_t a_heard) const
		{
			std::vector<Protocol::ContainerChange> out;
			for (const auto& report : reports) {
				if (AtOurPiece(report) && report.change.container == a_ref && report.sent != SETTLED && (report.sent == UNSENT || report.sent > a_heard)) {
					out.push_back(report.change);
				}
			}
			return out;
		}

		// Each of those moves' back (FriendBeforeOurs), in the order Ahead gave them.
		void SetBacks(std::uint32_t a_container, std::uint32_t a_item, std::span<const std::int64_t> a_backs)
		{
			std::size_t k = 0;
			for (auto& report : reports) {
				if (k < a_backs.size() && Matches(report, a_container, a_item)) {
					report.back = a_backs[k++];
				}
			}
		}

	private:
		void Deliver(const Ready& a_ready, const Apply& a_apply, const Own& a_own)
		{
			const auto& change = a_ready.change;
			if (ownIds.contains(change.playerId)) {
				// Made before the world we have: the save we loaded is from before it (or we don't remember
				// making it, and it came in a catch-up). A move made in the moments before a save it was in
				// is counted too when its echo is late (rare: the save would have to come within a round trip).
				const auto made = MadeIn(change.change);
				const bool lacking = made ? *made != world : a_ready.catchUp;
				if (lacking) {
					++ownSkipped;
					dups.OwnSkipped(change.change);
				}
				if (a_own) {
					a_own(change, lacking);
				}
				return;
			}
			dups.Foreign(change.change);
			if (Protocol::IsValid(change.change) || (change.playerId == 0 && Protocol::IsHandOver(change.change))) {
				a_apply(change);
			}
		}

		// The world our report a_change was made in, if we remember it; forgets it and the reports before it
		// (those the server dropped, or whose number our world had already).
		std::optional<std::uint32_t> MadeIn(const Protocol::ContainerChange& a_change)
		{
			const auto it = std::ranges::find_if(reports, [&](const Report& a_report) {
				return a_report.change == a_change;
			});
			if (it == reports.end()) {
				return std::nullopt;
			}
			const auto made = it->world;
			reports.erase(reports.begin(), std::next(it));
			return made;
		}

		static constexpr std::uint32_t UNSENT = 0;
		static constexpr std::uint32_t SETTLED = 0xFFFFFFFF;  // sent on an earlier connection, or never to be sent

		struct Report
		{
			Protocol::ContainerChange change;
			std::uint32_t             world = 0;
			std::int64_t              back = 0;       // OwnAhead::back
			bool                      player = true;  // OwnAhead::player
			std::uint32_t             sent = UNSENT;  // or which container change of ours on this connection it was, from 1
		};

		[[nodiscard]] bool AtOurPiece(const Report& a_report) const
		{
			return a_report.world == world && a_report.change.builder != 0 && ownIds.contains(a_report.change.builder);
		}

		[[nodiscard]] bool Matches(const Report& a_report, std::uint32_t a_container, std::uint32_t a_item) const
		{
			return a_report.world == world && a_report.change.container == a_container && a_report.change.item == a_item && a_report.change.builder == 0 &&
			       a_report.change.count != 0;
		}

		std::uint64_t                     session = 0;
		std::uint32_t                     world = 0;  // which world (counted by loads) our game has now
		std::deque<Report>                reports;    // ours, oldest first, not yet back
		std::uint32_t                     sent = 0;   // container changes of ours sent on this connection
		bool                              anyUnsent = false;
		std::unordered_set<std::uint32_t> ownIds;  // a reconnect normally gets the old ID back, but not while the server still holds the old connection
		Ledger                            ledger;
		DupWatch                          dups;
		std::uint32_t                     ownSkipped = 0;
	};
}
