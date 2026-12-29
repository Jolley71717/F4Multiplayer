#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

// Whose share of the one pile is how much (Protocol::PileKind says how a stash goes in and a share comes back). The server's,
// beside its book of what each container holds (common/StorageBook.h): that one says whether a move may go through, this one who
// it is counted against. Modelled in specs/tla/SharedStorage.tla (Pile = TRUE); the rules named below are that model's
// (specs/tla/README.md, "Rules the design needs").
//
// - The shares of an item add up to what the container holds of it, while that is known (Fit). Player 0 is nobody: what was
//   there before anybody put anything in, and what the host's game says is there that no share covers.
// - A take uses nobody's first, then the taker's own share, then the largest one left (nobodyfirst, ownfirst, largest). The book
//   remembers whose each take used (Record::from), so one undone goes back to them (shareback), and what each player so owes the
//   others (Item::owes), so a put pays that back before it becomes the putter's own share (repay).
// - What a load undoes of a put is paid from the share it became, else by who used it, else from what is nobody's; never by
//   anybody else (nothird, userpays). What nobody pays for stays out: the caller logs it.
// - The pile may use only so much of the session's log (Room), the ways back of every share included, so a share that went in
//   can always come back, and ordinary loot always keeps its part.
//
// A container only some players may use will be a pile of its own, with the same shares; there is only everybody's yet
// (Protocol::PileEntry::access).
//
// Kept free of the server's loop so it can be tested (tests/StoragePileTests.cpp).
namespace StoragePile
{
	using Shares = std::map<std::uint32_t, std::int64_t>;  // player -> how many; none is 0
	using Log = std::span<const Protocol::IndexedContainerChange>;

	inline constexpr std::uint32_t NOBODY = 0;

	[[nodiscard]] inline std::int64_t Sum(const Shares& a_shares)
	{
		std::int64_t sum = 0;
		for (const auto& [player, count] : a_shares) {
			sum += count;
		}
		return sum;
	}

	[[nodiscard]] inline std::int64_t Of(const Shares& a_shares, std::uint32_t a_player)
	{
		const auto it = a_shares.find(a_player);
		return it != a_shares.end() ? it->second : 0;
	}

	inline void Add(Shares& a_shares, std::uint32_t a_player, std::int64_t a_count)
	{
		if (a_count != 0 && (a_shares[a_player] += a_count) == 0) {
			a_shares.erase(a_player);
		}
	}

	// a_count items out of the shares: from those named, in turn, then from the largest left, looked up again for each item (a
	// tie: the lowest player id). Never from nobody's unless named. What was used, by share.
	inline Shares Take(Shares& a_shares, std::int64_t a_count, std::span<const std::uint32_t> a_first)
	{
		Shares     used;
		const auto from = [&](std::uint32_t a_player, std::int64_t a_most) {
			const auto n = (std::min)(a_most, Of(a_shares, a_player));
			if (n > 0) {
				Add(a_shares, a_player, -n);
				Add(used, a_player, n);
				a_count -= n;
			}
		};
		for (const auto player : a_first) {
			from(player, (std::max)(a_count, std::int64_t{ 0 }));
		}
		while (a_count > 0) {
			// Those with the most, and how far down they go together before the next one has as many.
			std::int64_t               most = 0;
			std::int64_t               next = 0;
			std::vector<std::uint32_t> top;
			for (const auto& [player, count] : a_shares) {
				if (player == NOBODY) {
					continue;
				}
				if (count > most) {
					next = most;
					most = count;
					top.assign(1, player);
				} else if (count == most) {
					top.push_back(player);
				} else {
					next = (std::max)(next, count);
				}
			}
			if (most <= 0) {
				break;
			}
			const auto each = (std::min)(most - next, a_count / static_cast<std::int64_t>(top.size()));
			for (const auto player : top) {
				from(player, each > 0 ? each : (std::min)(a_count, std::int64_t{ 1 }));
			}
		}
		return used;
	}

	// a_count items back to whose they were (a_from: a take's record; players before nobody), what is over to a_else. What went
	// where.
	inline Shares Give(Shares& a_shares, std::int64_t a_count, const Shares& a_from, std::uint32_t a_else)
	{
		Shares     given;
		const auto to = [&](std::uint32_t a_player, std::int64_t a_most) {
			const auto n = (std::min)(a_most, a_count);
			if (n > 0) {
				Add(a_shares, a_player, n);
				Add(given, a_player, n);
				a_count -= n;
			}
		};
		for (const auto& [player, count] : a_from) {
			if (player != NOBODY) {
				to(player, count);
			}
		}
		to(NOBODY, Of(a_from, NOBODY));
		to(a_else, a_count);
		return given;
	}

	class Book
	{
	public:
		struct Item
		{
			Shares                          shares;
			std::map<std::uint32_t, Shares> owes;  // player -> whose, and how many: what their takes used of others' (or nobody's), less what they gave back
		};

		// A merge that goes back into a player's world as it was, or a share to hand out.
		struct Share
		{
			std::uint32_t container = 0;
			std::uint32_t item = 0;
			std::uint32_t player = 0;
			std::int64_t  count = 0;

			bool operator==(const Share&) const = default;
		};

		// ---- the containers -----------------------------------------------------------------------------------------

		// The host's game says what a container holds (a_held, every item). The first time, all of it is the host's share if their
		// player has used the container, else nobody's. From then on what is over the shares is nobody's, and what is lacking
		// goes off nobody's, then the host's share, then the largest: only the host's game changes the container untold.
		void Listed(std::uint32_t a_container, const std::map<std::uint32_t, std::int64_t>& a_held, std::uint32_t a_host, bool a_hostUsed)
		{
			SetHost(a_host);
			const bool first = !containers.contains(a_container);
			auto&      items = containers[a_container];
			for (const auto& [item, count] : a_held) {
				if (first) {
					Change(items[item].shares, a_hostUsed ? a_host : NOBODY, count);
				} else {
					items.try_emplace(item);
				}
			}
			for (auto& [item, entry] : items) {
				const auto held = a_held.find(item);
				Fit(entry, held != a_held.end() ? held->second : 0, {});
			}
		}

		// The container is no storage any more.
		void Forget(std::uint32_t a_container)
		{
			if (const auto it = containers.find(a_container); it != containers.end()) {
				containers.erase(it);
				Recount();
			}
		}

		// The player whose game keeps the true copies: their share never needs a way back.
		void SetHost(std::uint32_t a_host)
		{
			if (host != a_host) {
				host = a_host;
				Recount();
			}
		}

		[[nodiscard]] bool Knows(std::uint32_t a_container) const { return containers.contains(a_container); }

		// ---- moves, once numbered ---------------------------------------------------------------------------------------

		// a_change's own move by a_player: a take uses shares, a put pays back what they owe and is their share for the rest (nobody's
		// when the pile has no room for its way back). a_record: the number it is remembered under. a_held: what the container
		// holds of the item after it, when that is known.
		void Moved(std::uint32_t a_player, const Protocol::ContainerChange& a_change, std::uint32_t a_record, std::optional<std::int64_t> a_held)
		{
			const auto entry = At(a_change);
			if (!entry || a_player == NOBODY || a_change.count == 0) {
				return;
			}
			auto&  owes = entry->owes[a_player];
			Shares used;
			if (a_change.count < 0) {
				const std::uint32_t order[]{ NOBODY, a_player };
				used = Counted([&] { return Take(entry->shares, -static_cast<std::int64_t>(a_change.count), order); }, entry->shares);
				Owe(owes, a_player, used, 1);
			} else {
				const bool theirs = a_player == host || Of(entry->shares, a_player) > 0 || Room(1, 0);
				used = Counted([&] { return Give(entry->shares, a_change.count, Positive(owes), theirs ? a_player : NOBODY); }, entry->shares);
				Owe(owes, a_player, used, -1);
			}
			Tidy(*entry, a_player);
			records[a_record].from = std::move(used);
			if (a_held) {
				Fit(*entry, *a_held, {});
			}
		}

		// A change by nobody that no share is behind (what a first claim takes back out: StorageBook::BeforeClaim).
		void Untold(const Protocol::ContainerChange& a_change, std::optional<std::int64_t> a_held)
		{
			if (const auto entry = At(a_change); entry && a_held) {
				Fit(*entry, *a_held, {});
			}
		}

		// ---- a stash in, a share out ---------------------------------------------------------------------------------------

		// The numbered changes the pile may still use: a merge of a_shares new shares (each needs a way back, two changes) and
		// a_changes changes now. a_logLeft is set by the server each time (SetLog).
		[[nodiscard]] bool Room(std::size_t a_shares, std::size_t a_changes) const
		{
			const auto more = 2 * a_shares + a_changes;
			return marks.size() + Reserved() + more <= cap && logSize + Reserved() + more <= logMost;
		}

		// How much of the session's log is used, how much there is, and what of it the pile may use at most.
		void SetLog(std::size_t a_size, std::size_t a_most, std::size_t a_cap)
		{
			logSize = a_size;
			logMost = a_most;
			cap = a_cap;
		}

		// Numbered changes kept free for the ways back: two for each friend's share, one for each on its way.
		[[nodiscard]] std::size_t Reserved() const { return 2 * friendShares + pending.size(); }

		// Whether a merge of an item fits (Room).
		[[nodiscard]] bool MayMerge(std::uint32_t a_player, std::uint32_t a_container, std::uint32_t a_item) const
		{
			const auto entry = Find(a_container, a_item);
			return Room(entry && Of(entry->shares, a_player) > 0 ? 0 : 1, 1);
		}

		// Change a_index put a_player's stash in: all of it is their share.
		void Merged(std::uint32_t a_index, std::uint32_t a_player, const Protocol::ContainerChange& a_change, std::optional<std::int64_t> a_held)
		{
			marks[a_index] = { a_index, Protocol::PileKind::kMerge, a_player, a_change.count };
			if (const auto entry = At(a_change)) {
				Change(entry->shares, a_player, a_change.count);
				if (a_held) {
					Fit(*entry, *a_held, {});
				}
			}
		}

		// Change a_index took a_player's share out of the true copy: it is handed over once the host's game has done it.
		void Out(std::uint32_t a_index, std::uint32_t a_player, const Protocol::ContainerChange& a_change, std::optional<std::int64_t> a_held)
		{
			marks[a_index] = { a_index, Protocol::PileKind::kBack, a_player, -a_change.count };
			pending.insert(a_index);
			if (const auto entry = At(a_change)) {
				const std::uint32_t order[]{ a_player };
				Counted([&] { return Take(entry->shares, -static_cast<std::int64_t>(a_change.count), order); }, entry->shares);
				if (a_held) {
					Fit(*entry, *a_held, {});
				}
			}
		}

		// The host's game has every change before a_before in its world but those in a_waiting (ascending: their container isn't loaded
		// there): the shares out of the true copy by then, each once (the host's game does them again after a load). How many there
		// were is the log's, a shortfall taken off.
		std::vector<Share> Done(std::uint32_t a_before, Log a_log, std::span<const std::uint32_t> a_waiting = {})
		{
			std::vector<Share> out;
			for (auto it = pending.begin(); it != pending.end() && *it < a_before;) {
				const auto index = *it;
				if (std::ranges::binary_search(a_waiting, index)) {
					++it;
					continue;
				}
				it = pending.erase(it);
				const auto mark = marks.find(index);
				if (index < a_log.size() && mark != marks.end() && a_log[index].change.count < 0) {
					const auto& change = a_log[index].change;
					out.push_back({ change.container, change.item, mark->second.playerId, -static_cast<std::int64_t>(change.count) });
				}
			}
			return out;
		}

		// Change a_index hands a_share over.
		void Given(std::uint32_t a_index, const Share& a_share)
		{
			marks[a_index] = { a_index, Protocol::PileKind::kGive, a_share.player, static_cast<std::int32_t>(a_share.count) };
		}

		// The shares to hand out: a_player's (0: every friend's), at a_container (0: anywhere).
		[[nodiscard]] std::vector<Share> SharesOf(std::uint32_t a_player, std::uint32_t a_container = 0) const
		{
			std::vector<Share> out;
			for (const auto& [container, items] : containers) {
				if (a_container != 0 && container != a_container) {
					continue;
				}
				for (const auto& [item, entry] : items) {
					for (const auto& [player, count] : entry.shares) {
						if (count > 0 && player != NOBODY && player != host && (a_player == 0 || player == a_player)) {
							out.push_back({ container, item, player, count });
						}
					}
				}
			}
			return out;
		}

		// Shares of a_player's (0: anybody's) out of the true copy of a_container (0: any) and not handed over yet.
		[[nodiscard]] std::size_t Pending(std::uint32_t a_player, std::uint32_t a_container, Log a_log) const
		{
			return static_cast<std::size_t>(std::ranges::count_if(pending, [&](std::uint32_t a_index) {
				const auto mark = marks.find(a_index);
				return mark != marks.end() && (a_player == 0 || mark->second.playerId == a_player) &&
				       (a_container == 0 || (a_index < a_log.size() && a_log[a_index].change.container == a_container));
			}));
		}

		// Nothing in it is a friend's, nor on its way to one.
		[[nodiscard]] bool Idle() const { return friendShares == 0 && pending.empty(); }

		// ---- loads -----------------------------------------------------------------------------------------------------------

		// A friend's put a_index (theirs) is to be undone for their loaded world, a_count of it: who pays. What is left of a_count was
		// used by somebody who has no share now, and is nobody's to pay. How many come out of the true copy.
		std::int64_t PutUndone(std::uint32_t a_player, std::uint32_t a_index, const Protocol::ContainerChange& a_put, std::int64_t a_count)
		{
			const auto entry = At(a_put);
			if (!entry) {
				return a_count;
			}
			auto paid = Unput(*entry, a_player, Credit(a_player, a_index, a_put), a_count);
			const auto sum = Sum(paid);
			records[a_index].paid = std::move(paid);
			return sum;
		}

		// ... and done again (a later save loaded): who paid has it back.
		void PutRedone(std::uint32_t a_player, std::uint32_t a_index, const Protocol::ContainerChange& a_put, std::int64_t a_count)
		{
			if (const auto entry = At(a_put)) {
				const auto paid = records[a_index].paid;
				Counted([&] { return Give(entry->shares, a_count, paid, a_player); }, entry->shares);
				Reput(*entry, a_player, Credit(a_player, a_index, a_put), paid);
				records[a_index].paid.clear();
			}
		}

		// A player's take a_index is undone, a_count of it: back to whose shares it used. (Done again, it is Moved under its old number.)
		void TakeUndone(std::uint32_t a_player, std::uint32_t a_index, const Protocol::ContainerChange& a_take, std::int64_t a_count)
		{
			if (const auto entry = At(a_take)) {
				const auto from = FromOf(a_index);
				Counted([&] { return Give(entry->shares, a_count, from, a_player); }, entry->shares);
				Owe(entry->owes[a_player], a_player, from, -1);
				Tidy(*entry, a_player);
			}
		}

		// After any of those three, what the container holds now.
		void Fitted(const Protocol::ContainerChange& a_change, std::optional<std::int64_t> a_held) { Untold(a_change, a_held); }

		// a_player's merge a_index: their world could not give a_lacking of it again (0: it has it all, or did it whole). That much is
		// undone in the pile, once, whatever it was at their last settle: the change to be numbered by nobody (< 0: out), or 0.
		// a_unpaid: how many more or fewer than before nobody could pay for. a_commit false: whether there is anything to do.
		std::int32_t Debt(std::uint32_t a_player, std::uint32_t a_index, std::int32_t a_lacking, Log a_log, std::int64_t& a_unpaid)
		{
			a_unpaid = 0;
			const auto entry = a_index < a_log.size() ? At(a_log[a_index].change) : nullptr;
			if (!entry || !IsMergeOf(a_player, a_index)) {
				return 0;
			}
			const auto want = (std::min)(a_lacking, marks.at(a_index).count);
			auto&      record = records[a_index];
			if (want == record.debtWant) {
				return 0;
			}
			const auto before = record.debtMade;
			if (want > record.debtWant) {
				const auto paid = Unput(*entry, a_player, Shares{ { a_player, want } }, want - record.debtWant);
				for (const auto& [player, count] : paid) {
					Add(record.paid, player, count);
				}
				record.debtMade += static_cast<std::int32_t>(Sum(paid));
			} else {
				record.debtMade = (std::min)(record.debtMade, want);
				const auto back = Counted([&] { return Give(entry->shares, before - record.debtMade, record.paid, a_player); }, entry->shares);
				for (const auto& [player, count] : back) {
					Add(record.paid, player, -(std::min)(count, Of(record.paid, player)));
				}
				Reput(*entry, a_player, Shares{ { a_player, 1 } }, back);
			}
			a_unpaid = (want - record.debtMade) - (record.debtWant - before);
			record.debtWant = want;
			const auto change = before - record.debtMade;
			if (record.debtWant == 0 && record.paid.empty()) {
				records.erase(a_index);
			}
			return change;
		}

		// Whether Debt would change anything for a merge.
		[[nodiscard]] bool DebtDiffers(std::uint32_t a_player, std::uint32_t a_index, std::int32_t a_lacking) const
		{
			if (!IsMergeOf(a_player, a_index)) {
				return false;
			}
			const auto it = records.find(a_index);
			return (std::min)(a_lacking, marks.at(a_index).count) != (it != records.end() ? it->second.debtWant : 0);
		}

		// a_player's merges numbered from a_from up to a_to.
		[[nodiscard]] std::vector<std::uint32_t> MergesOf(std::uint32_t a_player, std::uint32_t a_from, std::uint32_t a_to) const
		{
			std::vector<std::uint32_t> out;
			for (auto it = marks.lower_bound(a_from); it != marks.end() && it->first < a_to; ++it) {
				if (IsMergeOf(a_player, it->first)) {
					out.push_back(it->first);
				}
			}
			return out;
		}

		// The host's world is a save's that lacks every change from a_from on: their own takes since go back to whose shares they used,
		// and their puts leave the shares they became. Each once: a second load of the same save finds them undone.
		void HostLoaded(std::uint32_t a_from, Log a_log)
		{
			for (std::size_t i = a_log.size(); i > a_from; --i) {
				const auto  index = static_cast<std::uint32_t>(i - 1);
				const auto& numbered = a_log[index];
				const auto  entry = numbered.playerId == host && host != NOBODY ? At(numbered.change) : nullptr;
				const auto  it = entry ? records.find(index) : records.end();
				if (it == records.end() || it->second.undone) {
					continue;
				}
				it->second.undone = true;
				const auto from = it->second.from;
				if (numbered.change.count < 0) {
					Counted([&] { return Give(entry->shares, -static_cast<std::int64_t>(numbered.change.count), from, host); }, entry->shares);
				} else {
					for (const auto& [player, count] : from) {
						Change(entry->shares, player, -(std::min)(count, Of(entry->shares, player)));
					}
				}
				Owe(entry->owes[host], host, from, numbered.change.count < 0 ? -1 : 1);
				Tidy(*entry, host);
			}
		}

		// ---- a shortfall -----------------------------------------------------------------------------------------------------

		// The host's game found the true copy a_missing short of change a_index (a take, a share out). a_log has the change as it was
		// numbered, or less a_missing: either way. a_undone: that take was undone already (StorageBook::Unpay follows). a_held:
		// what the container holds with a_missing added again. What came back goes to whose shares the take used; what doesn't,
		// as other takes used it since, is noted on them, so undoing one of those finds whose it was (shortnoted).
		void Short(std::uint32_t a_index, std::int32_t a_missing, bool a_undone, std::optional<std::int64_t> a_held, Log a_log)
		{
			if (a_index >= a_log.size()) {
				return;
			}
			const auto& numbered = a_log[a_index];
			const auto  entry = At(numbered.change);
			if (!entry) {
				return;
			}
			const auto mark = marks.find(a_index);
			const bool out = mark != marks.end() && mark->second.kind == Protocol::PileKind::kBack;
			const auto from = FromOf(a_index);
			const auto whose = out ? mark->second.playerId : !from.empty() ? from.rbegin()->first : NOBODY;
			const auto before = Sum(entry->shares);
			if (a_held) {
				Fit(*entry, *a_held, from);
			}
			// The later takes first. What the container's count seems to have back may be one of those too: the count never goes below
			// nothing (StorageBook), so a take numbered after this change that found nothing left didn't show in it. That much is in
			// nobody's share until the container is listed again, and noted all the same.
			const auto   back = std::clamp<std::int64_t>(Sum(entry->shares) - before, 0, a_missing);
			std::int64_t left = a_missing - back;
			std::int64_t later = back;
			for (auto it = records.rbegin(); left + later > 0 && it != records.rend(); ++it) {
				const bool after = it->first > a_index && !it->second.undone;
				if (it->first == a_index || it->first >= a_log.size() || marks.contains(it->first) || (left <= 0 && !after)) {
					continue;
				}
				const auto& other = a_log[it->first];
				if (other.change.count >= 0 || other.change.container != numbered.change.container || other.change.item != numbered.change.item) {
					continue;
				}
				const auto n = (std::min)(left + (after ? later : 0), -static_cast<std::int64_t>(other.change.count) - Sum(it->second.from));
				if (n > 0) {
					Add(it->second.from, whose, n);
					if (other.playerId != whose && other.playerId != NOBODY) {
						Add(entry->owes[other.playerId], whose, n);
						Tidy(*entry, other.playerId);
					}
					const auto of = (std::min)(left, n);
					left -= of;
					later -= n - of;
				}
			}
			if (!out && !a_undone && numbered.playerId != NOBODY && !from.empty()) {
				// The taker no longer owes what they never had.
				Shares     none;
				const auto never = Give(none, a_missing, from, numbered.playerId);
				Owe(entry->owes[numbered.playerId], numbered.playerId, never, -1);
				Tidy(*entry, numbered.playerId);
				auto& kept = records[a_index].from;
				for (const auto& [player, count] : never) {
					Add(kept, player, -(std::min)(count, Of(kept, player)));
				}
			}
		}

		// The true copy gave a_change.count of an undone take back that it never had: out again, from whose shares the undoing gave it to.
		void Unpaid(std::uint32_t a_index, const Protocol::ContainerChange& a_change, std::optional<std::int64_t> a_held)
		{
			const auto entry = At(a_change);
			if (!entry) {
				return;
			}
			std::vector<std::uint32_t> order;
			for (const auto& [player, count] : FromOf(a_index)) {
				if (player != NOBODY) {
					order.push_back(player);
				}
			}
			order.push_back(NOBODY);
			order.push_back(host);
			Counted([&] { return Take(entry->shares, -static_cast<std::int64_t>(a_change.count), order); }, entry->shares);
			if (a_held) {
				Fit(*entry, *a_held, {});
			}
		}

		// ---- what is known ---------------------------------------------------------------------------------------------------

		[[nodiscard]] Shares SharesAt(std::uint32_t a_container, std::uint32_t a_item) const
		{
			const auto entry = Find(a_container, a_item);
			return entry ? entry->shares : Shares{};
		}

		[[nodiscard]] std::int64_t Owes(std::uint32_t a_player, std::uint32_t a_whose, std::uint32_t a_container, std::uint32_t a_item) const
		{
			const auto entry = Find(a_container, a_item);
			const auto it = entry ? entry->owes.find(a_player) : std::map<std::uint32_t, Shares>::const_iterator{};
			return entry && it != entry->owes.end() ? Of(it->second, a_whose) : 0;
		}

		// The marks of the changes from a_from up to a_to, for the games that are sent those.
		[[nodiscard]] std::vector<Protocol::PileMark> Marks(std::uint32_t a_from = 0, std::uint32_t a_to = (std::numeric_limits<std::uint32_t>::max)()) const
		{
			std::vector<Protocol::PileMark> out;
			for (auto it = marks.lower_bound(a_from); it != marks.end() && it->first < a_to; ++it) {
				out.push_back(it->second);
			}
			return out;
		}

		// The marks of the shares on their way out of the true copy numbered before a_before: the host's game may have them waiting for
		// their container to load, and hears again that they are (with the rule off nothing else tells it that is storage).
		[[nodiscard]] std::vector<Protocol::PileMark> Waiting(std::uint32_t a_before) const
		{
			std::vector<Protocol::PileMark> out;
			for (auto it = pending.begin(); it != pending.end() && *it < a_before && out.size() < Protocol::MAX_PILE_MARKS; ++it) {
				if (const auto mark = marks.find(*it); mark != marks.end()) {
					out.push_back(mark->second);
				}
			}
			return out;
		}

		[[nodiscard]] std::optional<Protocol::PileMark> MarkOf(std::uint32_t a_index) const
		{
			const auto it = marks.find(a_index);
			return it != marks.end() ? std::optional{ it->second } : std::nullopt;
		}

		[[nodiscard]] bool Empty() const { return containers.empty() && marks.empty() && records.empty(); }

		// ---- the session file ------------------------------------------------------------------------------------------------

		[[nodiscard]] std::vector<Protocol::PileEntry> Entries() const
		{
			std::vector<Protocol::PileEntry> out;
			for (const auto& [container, items] : containers) {
				out.push_back({ container, 0, 0, {}, {} });  // (known, whether or not it holds anything)
				for (const auto& [item, entry] : items) {
					Protocol::PileEntry kept{ container, 0, item, List(entry.shares), {} };
					for (const auto& [player, owed] : entry.owes) {
						for (const auto& [whose, count] : owed) {
							kept.owes.push_back({ player, whose, count });
						}
					}
					if (!kept.shares.empty() || !kept.owes.empty()) {
						out.push_back(std::move(kept));
					}
				}
			}
			return out;
		}

		// (The shortfalls told are StorageBook's: the caller adds them.)
		[[nodiscard]] std::map<std::uint32_t, Protocol::PileRecord> Records() const
		{
			std::map<std::uint32_t, Protocol::PileRecord> out;
			for (const auto& [index, record] : records) {
				out[index] = { .index = index, .flags = record.undone ? Protocol::PileRecord::kUndone : std::uint8_t{ 0 }, .debtWant = record.debtWant, .debtMade = record.debtMade,
					.from = List(record.from), .paid = List(record.paid) };
			}
			for (const auto index : pending) {
				auto& record = out[index];
				record.index = index;
				record.flags |= Protocol::PileRecord::kPending;
			}
			return out;
		}

		void Restore(std::uint32_t a_host, std::span<const Protocol::PileMark> a_marks, std::span<const Protocol::PileEntry> a_entries, std::span<const Protocol::PileRecord> a_records)
		{
			Clear();
			host = a_host;
			for (const auto& mark : a_marks) {
				marks[mark.index] = mark;
			}
			for (const auto& kept : a_entries) {
				auto& items = containers[kept.container];
				if (kept.item == 0) {
					continue;
				}
				auto& entry = items[kept.item];
				entry.shares = Map(kept.shares);
				for (const auto& owed : kept.owes) {
					Add(entry.owes[owed.playerId], owed.whose, owed.count);
				}
			}
			for (const auto& kept : a_records) {
				if ((kept.flags & Protocol::PileRecord::kPending) != 0) {
					pending.insert(kept.index);
				}
				const bool undone = (kept.flags & Protocol::PileRecord::kUndone) != 0;
				if (undone || kept.debtWant != 0 || !kept.from.empty() || !kept.paid.empty()) {
					records[kept.index] = { Map(kept.from), Map(kept.paid), kept.debtWant, kept.debtMade, undone };
				}
			}
			Recount();
		}

		void Clear()
		{
			containers.clear();
			records.clear();
			marks.clear();
			pending.clear();
			host = 0;
			friendShares = 0;
		}

	private:
		struct Record
		{
			Shares       from;  // a take: whose shares it used; a put: whose it became
			Shares       paid;  // an undone put or merge: whose shares paid for it
			std::int32_t debtWant = 0;
			std::int32_t debtMade = 0;
			bool         undone = false;  // a move of the host's its own load undid
		};

		[[nodiscard]] const Item* Find(std::uint32_t a_container, std::uint32_t a_item) const
		{
			const auto it = containers.find(a_container);
			if (it == containers.end()) {
				return nullptr;
			}
			const auto entry = it->second.find(a_item);
			return entry != it->second.end() ? &entry->second : nullptr;
		}

		// The item a change is of, at a container the book knows; made if it is new there.
		Item* At(const Protocol::ContainerChange& a_change)
		{
			const auto it = containers.find(a_change.container);
			return it != containers.end() && a_change.builder == 0 && a_change.item != 0 && a_change.item != Protocol::CONTAINER_EMPTIED ? &it->second[a_change.item] : nullptr;
		}

		[[nodiscard]] bool IsMergeOf(std::uint32_t a_player, std::uint32_t a_index) const
		{
			const auto it = marks.find(a_index);
			return it != marks.end() && it->second.kind == Protocol::PileKind::kMerge && it->second.playerId == a_player;
		}

		[[nodiscard]] Shares FromOf(std::uint32_t a_index) const
		{
			const auto it = records.find(a_index);
			return it != records.end() ? it->second.from : Shares{};
		}

		// Whose share a put became.
		[[nodiscard]] Shares Credit(std::uint32_t a_player, std::uint32_t a_index, const Protocol::ContainerChange& a_put) const
		{
			auto from = FromOf(a_index);
			return from.empty() ? Shares{ { a_player, a_put.count } } : from;
		}

		static Shares Positive(const Shares& a_shares)
		{
			auto out = a_shares;
			std::erase_if(out, [](const auto& a_entry) { return a_entry.second <= 0; });
			return out;
		}

		static void Owe(Shares& a_owes, std::uint32_t a_player, const Shares& a_used, int a_sign)
		{
			for (const auto& [whose, count] : a_used) {
				if (whose != a_player) {
					Add(a_owes, whose, a_sign * count);
				}
			}
		}

		static void Tidy(Item& a_entry, std::uint32_t a_player)
		{
			if (const auto it = a_entry.owes.find(a_player); it != a_entry.owes.end() && it->second.empty()) {
				a_entry.owes.erase(it);
			}
		}

		// The shares add up to what the container holds: what is over goes to a_from's (a take found short), then to nobody; what is
		// lacking comes off nobody's, the host's, then the largest.
		void Fit(Item& a_entry, std::int64_t a_held, const Shares& a_from)
		{
			const auto over = (std::max)(a_held, std::int64_t{ 0 }) - Sum(a_entry.shares);
			if (over > 0) {
				Counted([&] { return Give(a_entry.shares, over, a_from, NOBODY); }, a_entry.shares);
			} else if (over < 0) {
				const std::uint32_t order[]{ NOBODY, host };
				Counted([&] { return Take(a_entry.shares, -over, order); }, a_entry.shares);
			}
		}

		// a_count of what a_player put in (which became a_credit's) out of the shares: whose share it is pays, else a player who used
		// theirs, else nobody's. What the put paid back of others' is owed them again. Who paid.
		Shares Unput(Item& a_entry, std::uint32_t a_player, Shares a_credit, std::int64_t a_count)
		{
			Shares paid;
			while (a_count > 0) {
				const auto whose = !a_credit.empty() ? a_credit.rbegin()->first : a_player;  // (players before nobody)
				auto       n = !a_credit.empty() ? (std::min)(a_count, a_credit.rbegin()->second) : a_count;
				auto       payer = whose;
				bool       user = false;
				if (Of(a_entry.shares, whose) <= 0) {
					payer = NOBODY;
					for (const auto& [player, owed] : a_entry.owes) {
						if (player != whose && Of(owed, whose) > 0 && Of(a_entry.shares, player) > 0) {
							payer = player;
							user = true;
							n = (std::min)(n, Of(owed, whose));
							break;
						}
					}
				}
				const auto has = Of(a_entry.shares, payer);
				n = has > 0 ? (std::min)(n, has) : n;
				if (whose != a_player) {
					Add(a_entry.owes[a_player], whose, n);
					Tidy(a_entry, a_player);
				}
				if (has > 0) {
					Change(a_entry.shares, payer, -n);
					Add(paid, payer, n);
					if (user) {
						Add(a_entry.owes[payer], whose, -n);
						Tidy(a_entry, payer);
					}
				}
				if (!a_credit.empty()) {
					Add(a_credit, whose, -n);
				}
				a_count -= n;
			}
			return paid;
		}

		// ... and in again: who paid is owed it no longer, or owes it again.
		void Reput(Item& a_entry, std::uint32_t a_player, const Shares& a_credit, const Shares& a_back)
		{
			const auto whose = !a_credit.empty() ? a_credit.rbegin()->first : a_player;
			if (whose != a_player) {
				Add(a_entry.owes[a_player], whose, -Sum(a_back));
				Tidy(a_entry, a_player);
			}
			if (whose == NOBODY) {
				return;
			}
			for (const auto& [player, count] : a_back) {
				if (player != whose && player != NOBODY) {
					Add(a_entry.owes[player], whose, count);
					Tidy(a_entry, player);
				}
			}
		}

		// Every change of a share goes through one of these two, so friendShares stays right.
		void Change(Shares& a_shares, std::uint32_t a_player, std::int64_t a_count)
		{
			Counted([&] {
				Add(a_shares, a_player, a_count);
				return Shares{};
			}, a_shares);
		}

		template <class F>
		Shares Counted(F&& a_change, const Shares& a_shares)
		{
			const auto before = Friends(a_shares);
			Shares     out = a_change();
			friendShares += Friends(a_shares);
			friendShares -= before;
			return out;
		}

		[[nodiscard]] std::size_t Friends(const Shares& a_shares) const
		{
			return static_cast<std::size_t>(std::ranges::count_if(a_shares, [&](const auto& a_entry) { return a_entry.first != NOBODY && a_entry.first != host && a_entry.second > 0; }));
		}

		void Recount()
		{
			friendShares = 0;
			for (const auto& [container, items] : containers) {
				for (const auto& [item, entry] : items) {
					friendShares += Friends(entry.shares);
				}
			}
		}

		static std::vector<Protocol::PileShare> List(const Shares& a_shares)
		{
			std::vector<Protocol::PileShare> out;
			for (const auto& [player, count] : a_shares) {
				out.push_back({ player, count });
			}
			return out;
		}

		static Shares Map(const std::vector<Protocol::PileShare>& a_list)
		{
			Shares out;
			for (const auto& share : a_list) {
				out[share.playerId] = share.count;
			}
			return out;
		}

		std::map<std::uint32_t, std::map<std::uint32_t, Item>> containers;  // those listed at least once -> item
		std::map<std::uint32_t, Record>                        records;     // by numbered change
		std::map<std::uint32_t, Protocol::PileMark>            marks;       // the pile's own numbered changes
		std::set<std::uint32_t>                                pending;     // shares out of the true copy, not handed over yet
		std::uint32_t                                          host = 0;
		std::size_t                                            friendShares = 0;  // friends' shares above 0, over every item (Reserved)
		std::size_t                                            logSize = 0;
		std::size_t                                            logMost = 0;
		std::size_t                                            cap = 0;
	};
}
