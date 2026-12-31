#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <unordered_map>
#include <set>
#include <utility>
#include <vector>

// The server's book of shared storage (Protocol::SessionRules::sharedStorage): a home's or a settlement's container has
// one true copy, the host's game's, and this book is what the server knows of it, so it can tell whether a friend's take
// or put at their copy may go through.
//
// - Owners. The host's game claims each container its world calls storage by listing it (List): what it holds of what the
//   session shares, as of the change its ledger takes next (asOf). Only the host's game claims: its world is the
//   session's. (A dedicated server has no host's game, so nothing is ever claimed there and storage stays as in 0.9.2.)
//   Owners are kept with the session (SessionFile), so a container claimed once is the host's until its game gives it
//   back (Release: a workbench of a settlement its player lost). One given back is nobody's from the next change on;
//   what was numbered there while it was kept stays as it is. The book remembers where it was given back (kept with the
//   session too), so a later claim counts only the moves made since (BeforeClaim).
// - What it holds. The listing, plus every change numbered for it since that its keeper's world hadn't had yet: the
//   friends' moves from asOf on (the keeper's own, sent before the listing, are in it). Each numbered change moves it
//   on (Numbered).
// - Fresh or not. A listing describes the world its keeper had when it was made. The keeper loading a save, saying hello
//   again or leaving makes every listing of theirs stale (Stale): until their world lists a container again, it is closed
//   to friends, and every move a friend makes there is refused. So a move the server can't check is refused, never let
//   through to dupe or wipe an item.
// - Viewers. A friend whose container menu is open on their copy (Open, Close): only their moves are checked and let
//   through; moves at a copy nobody views (an old copy's contents, which are its player's own) are refused.
//
// A take that went through and then found the keeper's container short (its world reloaded before the server heard)
// comes back from the keeper's game as a shortfall (Short): the taker's game is told to give back what was missing.
//
// A friend's world that lacks one of their numbered moves (a load from before it) is put right in the true copy, never
// in their inventory (Settle): the move is undone there, once, by a change by nobody, and done again if a later load's
// world has it after all. A move their game made that the session never numbered (lost with the connection) goes through
// late, at the container they viewed last (Check's a_late).
//
// Kept free of the server's loop so it can be tested (tests/StorageBookTests.cpp).
namespace StorageBook
{
	enum class Verdict : std::uint8_t
	{
		kNotStorage,  // nobody keeps it: an ordinary container, as before
		kKeeper,      // the keeper's own move: its world is the truth, always numbered
		kAccept,      // a friend's move that the book holds enough for
		kClosed,      // the keeper is away, or hasn't listed it since their world last loaded
		kNotViewing,  // the friend's menu isn't open on it
		kNotHeld,     // a take of more than it holds, or an emptied marker
		kCantHold,    // a put of an item the keeper's game lacks, or of a new item into a full listing
	};

	enum class Listed : std::uint8_t
	{
		kClaimed,     // claimed by the host's game for the first time (see BeforeClaim)
		kTaken,       // listed again by the host's game (or taken over by its new ID)
		kNotHost,     // only the host's game claims
		kFull,        // the book has MAX_CONTAINERS and this one is new
	};

	// A friend's view, answered.
	struct Viewed
	{
		enum class Kind : std::uint8_t
		{
			kShown,       // contents: what the book holds, as of the next number the server gives
			kClosed,      // closed for now (Verdict::kClosed)
			kNotStorage,  // nobody keeps it
			kOwn,         // the keeper's own container: nothing to view
		};
		Kind                     kind = Kind::kNotStorage;
		Protocol::StorageListing contents;
	};

	// A viewer to tell their view closed (the keeper went stale or away).
	struct Closed
	{
		std::uint32_t container = 0;
		std::uint32_t viewer = 0;
	};

	class Book
	{
	public:
		static constexpr std::size_t MAX_CONTAINERS = 4096;
		static constexpr std::size_t MAX_VIEWERS = 8;            // per container (a session has a few players)
		static constexpr std::size_t MAX_SHORTS_REMEMBERED = 4096;  // numbered takes already answered for a shortfall
		static constexpr std::size_t MAX_REVERSED = 1u << 16;    // friends' moves the true copy undid (a settle), kept with the session

		explicit Book(std::size_t a_maxContainers = MAX_CONTAINERS) :
			maxContainers(a_maxContainers)
		{}

		// ---- the keeper ---------------------------------------------------------------------------------------

		// The host's game says what a_listing.container holds (and claims it). a_log: the session's numbered changes, so the
		// friends' moves its world hadn't had yet (from a_listing.asOf on) count. a_host: the player is the host's own game.
		// a_changed: set when the owner table changed (a new entry, or a new keeper), so the games are told. a_out: of the keeper's own
		// changes, which are in its listing otherwise, those that took its player's share out for it (they lost access): not in one
		// made before their game heard of them.
		Listed List(std::uint32_t a_player, bool a_host, const Protocol::StorageListing& a_listing, std::span<const Protocol::IndexedContainerChange> a_log,
			bool* a_changed = nullptr, const std::function<bool(std::uint32_t a_index)>& a_out = {})
		{
			if (a_changed) {
				*a_changed = false;
			}
			if (!a_host) {
				return Listed::kNotHost;
			}
			bool claimed = false;
			auto it = entries.find(a_listing.container);
			if (it == entries.end()) {
				if (entries.size() >= maxContainers) {
					return Listed::kFull;
				}
				it = entries.emplace(a_listing.container, Entry{ .since = static_cast<std::uint32_t>(a_log.size()) }).first;
				if (const auto back = released.find(a_listing.container); back != released.end()) {
					it->second.from = back->second;  // kept before and given back: only the moves since then were ordinary loot
					released.erase(back);
				}
				claimed = true;
				if (a_changed) {
					*a_changed = true;
				}
			} else if (it->second.keeper != a_player && a_changed) {
				*a_changed = true;  // another host's game (the session file went to another PC): the host's world is the session's
			}
			auto& entry = it->second;
			entry.keeper = a_player;
			entry.fresh = true;
			entry.flags = a_listing.flags;
			entry.held.clear();
			for (const auto& stack : a_listing.stacks) {
				if (stack.item != 0 && stack.count > 0 && entry.held.size() < Protocol::MAX_STORAGE_STACKS) {
					entry.held[stack.item] += stack.count;
				}
			}
			for (std::size_t i = (std::min<std::size_t>)(a_listing.asOf, a_log.size()); i < a_log.size(); ++i) {
				const auto& change = a_log[i];
				if (change.change.container == a_listing.container && (change.playerId != a_player || (a_out && a_out(change.index))) &&
					change.change.item != Protocol::CONTAINER_EMPTIED) {
					Move(entry, change.change, true);  // (it was let in: a full listing made before it doesn't put it out)
				}
			}
			return claimed ? Listed::kClaimed : Listed::kTaken;
		}

		// What a_container's first claim takes back out of the true copy: the friends' moves there before it (ordinary loot,
		// mirrored into the keeper's copy) that put more in than they took out, item by item. Those items are in the friends'
		// own copies still (their stash there, set aside while they view the keeper's), or back in a world they loaded from
		// before the put: either way the keeper's copy must not hold them too, or a friend who put, loaded and put again
		// before the claim could take them all out after it. No more than everyone's moves there added (the keeper's own
		// takes, or others', took some), nor than the listing holds. Each comes with the friend whose it is, whose share of the
		// log it is counted against: several friends who put the same item in get one each, those who put the most first, and
		// none more than they put. Their games are told (PileKind::kUnput). For a container that was kept before and given back (Release), only the
		// moves since it was given back count: the ones before were counted at its first claim, or were made at the true copy.
		struct Unput
		{
			Protocol::ContainerChange change;
			std::uint32_t             player = 0;
		};

		[[nodiscard]] std::vector<Unput> BeforeClaim(std::uint32_t a_container, std::span<const Protocol::IndexedContainerChange> a_log) const
		{
			const auto it = entries.find(a_container);
			if (it == entries.end()) {
				return {};
			}
			const auto&                                                     entry = it->second;
			std::map<std::uint32_t, std::int64_t>                           everyone;
			std::map<std::uint32_t, std::map<std::uint32_t, std::int64_t>> friends;  // item -> player -> what they put, net
			const auto                                                      to = (std::min<std::size_t>)(entry.since, a_log.size());
			for (std::size_t i = (std::min<std::size_t>)(entry.from, to); i < to; ++i) {
				const auto& change = a_log[i];
				if (change.change.container != a_container || change.change.item == Protocol::CONTAINER_EMPTIED || change.playerId == 0) {
					continue;
				}
				everyone[change.change.item] += change.change.count;
				if (change.playerId != entry.keeper) {
					friends[change.change.item][change.playerId] += change.change.count;
				}
			}
			std::vector<Unput> out;
			for (const auto& [item, players] : friends) {
				std::int64_t                                        put = 0;
				std::vector<std::pair<std::int64_t, std::uint32_t>> putters;  // how many, who
				for (const auto& [player, net] : players) {
					put += net;
					if (net > 0) {
						putters.push_back({ net, player });
					}
				}
				std::ranges::stable_sort(putters, std::ranges::greater{}, &std::pair<std::int64_t, std::uint32_t>::first);
				auto count = (std::min)(put, everyone[item]);
				if (entry.fresh) {
					const auto held = entry.held.find(item);
					count = (std::min)(count, held != entry.held.end() ? held->second : std::int64_t{ 0 });
				}
				count = (std::min<std::int64_t>)(count, std::numeric_limits<std::int32_t>::max());
				for (const auto& [net, player] : putters) {
					if (const auto theirs = (std::min)(count, net); theirs > 0) {
						out.push_back({ { a_container, item, static_cast<std::int32_t>(-theirs) }, player });
						count -= theirs;
					}
				}
			}
			return out;
		}

		// What the session had put into a_player's own copy of a container before it was kept, by item, and nobody took since: the
		// moves of the log up to there, a take using it first (as StashWorld::Mirrored counts them live), less a_unput, what the
		// claim gave back to them of their own. The keeper's copy has those things too. A world from before 0.44.0 doesn't know.
		// One kept before and given back: the takes from before that may have been made at the true copy, which left theirs alone,
		// so none of those count. Too many leaves something of theirs out of the pile, too few would double it.
		[[nodiscard]] std::map<std::uint32_t, std::int64_t> Earlier(std::uint32_t a_container, std::span<const Protocol::IndexedContainerChange> a_log, std::span<const Protocol::PileMark> a_unput) const
		{
			std::map<std::uint32_t, std::int64_t> there;
			const auto                            it = entries.find(a_container);
			if (it == entries.end()) {
				return there;
			}
			for (std::size_t i = 0; i < (std::min<std::size_t>)(it->second.since, a_log.size()); ++i) {
				const auto& change = a_log[i];
				if (change.change.container != a_container || change.change.item == Protocol::CONTAINER_EMPTIED || change.playerId == 0 || (i < it->second.from && change.change.count < 0)) {
					continue;
				}
				auto& count = there[change.change.item];
				count = (std::max)(std::int64_t{ 0 }, count + change.change.count);
			}
			for (const auto& mark : a_unput) {
				if (mark.index >= a_log.size() || a_log[mark.index].change.container != a_container) {
					continue;
				}
				if (const auto count = there.find(a_log[mark.index].change.item); count != there.end()) {
					count->second -= mark.count;
				}
			}
			std::erase_if(there, [](const auto& a_entry) { return a_entry.second <= 0; });
			return there;
		}

		// The keeper's world is not the one its listings described any more (it loaded a save, said hello again, or left).
		// Returns the viewers to tell their view closed; they are viewers no more.
		std::vector<Closed> Stale(std::uint32_t a_keeper)
		{
			std::vector<Closed> closed;
			for (auto& [container, entry] : entries) {
				if (entry.keeper != a_keeper) {
					continue;
				}
				entry.fresh = false;
				entry.held.clear();
				for (const auto viewer : entry.viewers) {
					closed.push_back({ container, viewer });
				}
				entry.viewers.clear();
			}
			return closed;
		}

		// A player left: they view nothing, and what they keep is stale (see Stale).
		std::vector<Closed> Left(std::uint32_t a_player)
		{
			for (auto& [container, entry] : entries) {
				std::erase(entry.viewers, a_player);
			}
			return Stale(a_player);
		}

		// The keeper's game gives a container back: it is no longer storage it keeps (a workbench of a settlement its player
		// lost). Only its keeper can. Returns the viewers to tell their view closed, or nothing when a_keeper doesn't keep
		// it. From here nobody keeps it: a move there is an ordinary one again (Check: kNotStorage), and a friend's numbered
		// move from while it was kept is never undone by a settle (Settle finds no entry; after a later claim it is from
		// before that). a_logSize: the first change numbered after, remembered for a later claim (List, BeforeClaim).
		std::optional<std::vector<Closed>> Release(std::uint32_t a_keeper, std::uint32_t a_container, std::size_t a_logSize)
		{
			const auto it = entries.find(a_container);
			if (it == entries.end() || it->second.keeper != a_keeper) {
				return std::nullopt;
			}
			std::vector<Closed> closed;
			for (const auto viewer : it->second.viewers) {
				closed.push_back({ a_container, viewer });
			}
			entries.erase(it);
			std::erase_if(lastViewed, [&](const auto& a_entry) { return a_entry.second == a_container; });
			if (released.size() < maxContainers || released.contains(a_container)) {
				released[a_container] = static_cast<std::uint32_t>(a_logSize);
			}
			return closed;
		}

		// The first change numbered after a_container was given back; nothing while it is kept, or if it never was.
		[[nodiscard]] std::optional<std::uint32_t> ReleasedAt(std::uint32_t a_container) const
		{
			const auto it = released.find(a_container);
			return it != released.end() ? std::optional{ it->second } : std::nullopt;
		}

		// ---- moves ----------------------------------------------------------------------------------------------

		// Whether a player's move at a container may be numbered. a_canHold: whether the keeper's game has the item (a
		// friend's put of a mod's item it lacks would vanish there). a_late: a move their game made before its connection
		// went and the session never numbered (a settle's): it needs no view, only to be at the container they viewed last;
		// a take goes through whatever the book holds (it was made against the true copy as it was shown; the keeper's world
		// finds a shortfall), and either goes through while the listing is stale (the keeper's world applies it).
		Verdict Check(std::uint32_t a_player, const Protocol::ContainerChange& a_change, const std::function<bool(std::uint32_t a_keeper, std::uint32_t a_item)>& a_canHold = {},
			bool a_late = false) const
		{
			const auto it = entries.find(a_change.container);
			if (it == entries.end()) {
				return Verdict::kNotStorage;
			}
			const auto& entry = it->second;
			if (entry.keeper == a_player) {
				return Verdict::kKeeper;
			}
			if (a_late) {
				if (LastViewed(a_player) != a_change.container) {
					return Verdict::kNotViewing;
				}
				if (a_change.item == Protocol::CONTAINER_EMPTIED) {
					return Verdict::kNotHeld;
				}
				if (a_change.count < 0) {
					return Verdict::kAccept;
				}
				return a_canHold && !a_canHold(entry.keeper, a_change.item) ? Verdict::kCantHold : Verdict::kAccept;
			}
			if (!entry.fresh) {
				return Verdict::kClosed;
			}
			if (!std::ranges::contains(entry.viewers, a_player)) {
				return Verdict::kNotViewing;
			}
			if (a_change.item == Protocol::CONTAINER_EMPTIED) {
				return Verdict::kNotHeld;
			}
			if (a_change.count < 0) {
				const auto held = entry.held.find(a_change.item);
				return held != entry.held.end() && held->second >= -static_cast<std::int64_t>(a_change.count) ? Verdict::kAccept : Verdict::kNotHeld;
			}
			if (a_canHold && !a_canHold(entry.keeper, a_change.item)) {
				return Verdict::kCantHold;
			}
			if (!entry.held.contains(a_change.item) && entry.held.size() >= Protocol::MAX_STORAGE_STACKS) {
				return Verdict::kCantHold;
			}
			return Verdict::kAccept;
		}

		// A change the server numbered: what the container holds moves on. False when it took more than the book held (the
		// keeper's own take of what a friend's take, numbered first, already had: the keeper's game finds the shortfall).
		bool Numbered(const Protocol::IndexedContainerChange& a_change)
		{
			const auto it = entries.find(a_change.change.container);
			if (it == entries.end() || !it->second.fresh || a_change.change.item == Protocol::CONTAINER_EMPTIED) {
				return true;
			}
			return Move(it->second, a_change.change);
		}

		// The first change numbered while a_container was kept (0 when nobody keeps it).
		[[nodiscard]] std::uint32_t Since(std::uint32_t a_container) const
		{
			const auto it = entries.find(a_container);
			return it != entries.end() ? it->second.since : 0;
		}

		// ---- settling (Protocol::StorageSettle) -------------------------------------------------------------------

		// A friend's numbered move a_index, which their world lacks (a_has false: undo it in the true copy) or has (true: do
		// again one undone before). What the true copy is to do, to be numbered as a change by nobody; nothing when it is as
		// their world has it already, or the move isn't one of a_player's own at storage another game keeps. Each is undone
		// at most once until done again, and doing it again does the opposite of what the undoing did: a modified game can
		// take out of a chest no more than its own puts there put in.
		// A move made before the container was claimed (index < since) is never undone here: it was ordinary loot, and the
		// claim took what friends put in then back out of the true copy already (BeforeClaim).
		// A take out of the true copy (a put undone, a take done again) is no more than the book holds while it is listed
		// (the rest went to others meanwhile); while it is stale, all of it (the keeper's world applies what is there).
		// a_commit false: what it would be, changing nothing, before what the book holds caps it (the server first sees whether
		// the player's share has room for all of a settle: a cap may be lifted by a change before it in the same settle).
		// a_most: no more than this may come out (the one pile: what the shares behind an undone put can pay, StoragePile::PutUndone).
		std::optional<Protocol::ContainerChange> Settle(std::uint32_t a_player, std::uint32_t a_index, bool a_has, std::span<const Protocol::IndexedContainerChange> a_log,
			bool a_commit = true, std::optional<std::int64_t> a_most = std::nullopt)
		{
			if (a_index >= a_log.size() || a_player == 0) {
				return std::nullopt;
			}
			const auto& move = a_log[a_index];
			const auto  it = entries.find(move.change.container);
			if (move.playerId != a_player || !Protocol::IsValid(move.change) || move.change.item == Protocol::CONTAINER_EMPTIED || it == entries.end() ||
				it->second.keeper == a_player || a_index < it->second.since) {
				return std::nullopt;
			}
			const auto reversal = reversed.find(a_index);
			std::int64_t count = 0;
			if (!a_has && reversal == reversed.end()) {
				if (reversed.size() >= MAX_REVERSED) {
					return std::nullopt;
				}
				count = -static_cast<std::int64_t>(move.change.count);
			} else if (a_has && reversal != reversed.end()) {
				count = -static_cast<std::int64_t>(reversal->second.count);
			} else {
				return std::nullopt;
			}
			if (!a_commit) {
				return count == 0 ? std::nullopt : std::optional{ Protocol::ContainerChange{ move.change.container, move.change.item, static_cast<std::int32_t>(count) } };
			}
			if (count < 0 && it->second.fresh) {
				const auto held = it->second.held.find(move.change.item);
				count = -(std::min)(-count, held != it->second.held.end() ? held->second : 0);
			}
			if (count < 0 && a_most) {
				count = -(std::min)(-count, *a_most);
			}
			if (a_has) {
				reversed.erase(reversal);
			} else {
				reversed[a_index] = { a_player, static_cast<std::int32_t>(count) };
			}
			if (count == 0) {
				return std::nullopt;
			}
			return Protocol::ContainerChange{ move.change.container, move.change.item, static_cast<std::int32_t>(count) };
		}

		// a_player's moves the true copy undid, numbered from a_from up to a_to: those a settle that doesn't call them lacking
		// does again.
		[[nodiscard]] std::vector<std::uint32_t> ReversedOf(std::uint32_t a_player, std::uint32_t a_from, std::uint32_t a_to) const
		{
			std::vector<std::uint32_t> out;
			for (auto it = reversed.lower_bound(a_from); it != reversed.end() && it->first < a_to; ++it) {
				if (it->second.player == a_player) {
					out.push_back(it->first);
				}
			}
			return out;
		}

		[[nodiscard]] bool Reversed(std::uint32_t a_index) const { return reversed.contains(a_index); }

		// What the undoing of a_index did to the true copy (< 0 taken out), if it is undone.
		[[nodiscard]] std::optional<std::int32_t> ReversedBy(std::uint32_t a_index) const
		{
			const auto it = reversed.find(a_index);
			return it != reversed.end() ? std::optional{ it->second.count } : std::nullopt;
		}

		// For the session file, and back from it.
		[[nodiscard]] std::vector<Protocol::StorageReversal> Reversals() const
		{
			std::vector<Protocol::StorageReversal> out;
			out.reserve(reversed.size());
			for (const auto& [index, reversal] : reversed) {
				out.push_back({ index, reversal.player, reversal.count });
			}
			return out;
		}

		void Restore(const Protocol::StorageReversal& a_reversal, std::size_t a_logSize)
		{
			if (a_reversal.playerId != 0 && a_reversal.index < a_logSize && (reversed.size() < MAX_REVERSED || reversed.contains(a_reversal.index))) {
				reversed[a_reversal.index] = { a_reversal.playerId, a_reversal.count };
			}
		}

		// The container a player viewed last (their view may have closed since): their moves the session never numbered (a
		// settle's late ones, lost with the connection) go through there and only there.
		[[nodiscard]] std::optional<std::uint32_t> LastViewed(std::uint32_t a_player) const
		{
			const auto it = lastViewed.find(a_player);
			return it != lastViewed.end() ? std::optional{ it->second } : std::nullopt;
		}

		// The keeper's game applied numbered take a_index (a friend's) and its container held a_missing fewer than taken.
		// The refusal for the friend who took it, once per change; nothing for a change that isn't a friend's take at a
		// container a_keeper keeps, or more than was taken.
		std::optional<std::pair<std::uint32_t, Protocol::StorageRefusal>> Short(std::uint32_t a_keeper, const Protocol::StorageShort& a_short,
			std::span<const Protocol::IndexedContainerChange> a_log)
		{
			if (a_short.index >= a_log.size() || shorts.contains(a_short.index)) {
				return std::nullopt;
			}
			const auto& numbered = a_log[a_short.index];
			const auto  it = entries.find(numbered.change.container);
			if (it == entries.end() || it->second.keeper != a_keeper || numbered.playerId == a_keeper || numbered.change.count >= 0 ||
				numbered.change.item == Protocol::CONTAINER_EMPTIED || a_short.missing <= 0 || a_short.missing > -static_cast<std::int64_t>(numbered.change.count)) {
				return std::nullopt;
			}
			if (shorts.size() >= MAX_SHORTS_REMEMBERED) {
				shorts.erase(shorts.begin());
			}
			shorts[a_short.index] = { numbered.playerId, a_short.missing };
			// The book has it again at once: the keeper lists the container again, but a take the friend's game answers with
			// (their item put back before the shortfall reached them) may come first.
			if (it->second.fresh) {
				Move(it->second, { numbered.change.container, numbered.change.item, a_short.missing });
			}
			return std::pair{ numbered.playerId, Protocol::StorageRefusal{ numbered.change.container, numbered.change.item, -a_short.missing, a_short.index, Protocol::StorageReason::kShort } };
		}

		// A take found a_missing fewer than taken (Short), that the true copy had undone already (Settle: its taker loaded a save
		// from before it): the undoing put back what the container never gave. What is to go out of it again, to be numbered
		// as a change by nobody; no more than the book holds while it is listed (the rest went to others meanwhile). a_owed:
		// how many it calls for. Doing the take again later takes that much less.
		std::optional<Protocol::ContainerChange> Unpay(std::uint32_t a_index, std::int32_t a_missing, std::span<const Protocol::IndexedContainerChange> a_log, std::int32_t& a_owed)
		{
			a_owed = 0;
			const auto reversal = reversed.find(a_index);
			if (reversal == reversed.end() || reversal->second.count <= 0 || a_missing <= 0 || a_index >= a_log.size()) {
				return std::nullopt;
			}
			a_owed = (std::min)(a_missing, reversal->second.count);
			reversal->second.count -= a_owed;
			const auto&  change = a_log[a_index].change;
			std::int64_t count = a_owed;
			if (const auto it = entries.find(change.container); it != entries.end() && it->second.fresh) {
				const auto held = it->second.held.find(change.item);
				count = (std::min)(count, held != it->second.held.end() ? held->second : 0);
			}
			return count > 0 ? std::optional{ Protocol::ContainerChange{ change.container, change.item, static_cast<std::int32_t>(-count) } } : std::nullopt;
		}

		// The refusals of a_player's takes found short (Short) that were numbered before a_before, for a game that may have
		// missed them: said again after a world state from a_before on, whose world has those takes. (A take from there on comes
		// with that world state as it was in the end.) A game that gave one back already leaves it (StorageView::Side::Refused).
		[[nodiscard]] std::vector<Protocol::StorageRefusal> ShortsOf(std::uint32_t a_player, std::uint32_t a_before, std::span<const Protocol::IndexedContainerChange> a_log) const
		{
			std::vector<Protocol::StorageRefusal> out;
			for (auto it = shorts.begin(); it != shorts.end() && it->first < a_before && it->first < a_log.size(); ++it) {
				if (a_player != 0 && it->second.player == a_player) {
					const auto& change = a_log[it->first].change;
					out.push_back({ change.container, change.item, -it->second.missing, it->first, Protocol::StorageReason::kShort });
				}
			}
			return out;
		}

		// The shortfalls answered, for the session file (with the one pile: Protocol::PileRecord), and back from it.
		struct Told
		{
			std::uint32_t index = 0;
			std::uint32_t player = 0;
			std::int32_t  missing = 0;
		};
		[[nodiscard]] std::vector<Told> Shortfalls() const
		{
			std::vector<Told> out;
			for (const auto& [index, shortfall] : shorts) {
				out.push_back({ index, shortfall.player, shortfall.missing });
			}
			return out;
		}

		void RestoreShort(const Told& a_told)
		{
			if (a_told.missing > 0 && shorts.size() < MAX_SHORTS_REMEMBERED) {
				shorts[a_told.index] = { a_told.player, a_told.missing };
			}
		}

		// ---- viewers --------------------------------------------------------------------------------------------

		// A friend opened their copy: what it holds, as of a_next (the number the server gives next), when it is open.
		Viewed Open(std::uint32_t a_player, std::uint32_t a_container, std::uint32_t a_next)
		{
			const auto it = entries.find(a_container);
			if (it == entries.end()) {
				return {};
			}
			auto& entry = it->second;
			if (entry.keeper == a_player) {
				return { Viewed::Kind::kOwn };
			}
			if (!entry.fresh) {
				return { Viewed::Kind::kClosed };
			}
			if (!std::ranges::contains(entry.viewers, a_player)) {
				if (entry.viewers.size() >= MAX_VIEWERS) {
					entry.viewers.erase(entry.viewers.begin());
				}
				entry.viewers.push_back(a_player);
			}
			if (lastViewed.size() < MAX_CONTAINERS || lastViewed.contains(a_player)) {
				lastViewed[a_player] = a_container;
			}
			return { Viewed::Kind::kShown, Contents(a_container, entry, a_next) };
		}

		void Close(std::uint32_t a_player, std::uint32_t a_container)
		{
			if (const auto it = entries.find(a_container); it != entries.end()) {
				std::erase(it->second.viewers, a_player);
			}
		}

		// Every view of a player's closes (their world is to settle first): the containers.
		std::vector<std::uint32_t> CloseViews(std::uint32_t a_player)
		{
			std::vector<std::uint32_t> closed;
			for (auto& [container, entry] : entries) {
				if (std::erase(entry.viewers, a_player) != 0) {
					closed.push_back(container);
				}
			}
			return closed;
		}

		// What a container holds, as of a_next, for its viewers (after the keeper listed it again).
		[[nodiscard]] Protocol::StorageListing ContentsOf(std::uint32_t a_container, std::uint32_t a_next) const
		{
			const auto it = entries.find(a_container);
			return it != entries.end() ? Contents(a_container, it->second, a_next) : Protocol::StorageListing{ a_container, a_next, {}, 0 };
		}

		[[nodiscard]] std::vector<std::uint32_t> Viewers(std::uint32_t a_container) const
		{
			const auto it = entries.find(a_container);
			return it != entries.end() ? it->second.viewers : std::vector<std::uint32_t>{};
		}

		// ---- what is known ----------------------------------------------------------------------------------------

		[[nodiscard]] std::optional<std::uint32_t> KeeperOf(std::uint32_t a_container) const
		{
			const auto it = entries.find(a_container);
			return it != entries.end() ? std::optional{ it->second.keeper } : std::nullopt;
		}

		[[nodiscard]] bool Fresh(std::uint32_t a_container) const
		{
			const auto it = entries.find(a_container);
			return it != entries.end() && it->second.fresh;
		}

		// How many of a_item the book holds for a container (0 when stale or unknown).
		[[nodiscard]] std::int64_t Held(std::uint32_t a_container, std::uint32_t a_item) const
		{
			const auto it = entries.find(a_container);
			if (it == entries.end()) {
				return 0;
			}
			const auto held = it->second.held.find(a_item);
			return held != it->second.held.end() ? held->second : 0;
		}

		// ... of every item; none when it is stale or unknown.
		[[nodiscard]] std::map<std::uint32_t, std::int64_t> HeldAll(std::uint32_t a_container) const
		{
			const auto it = entries.find(a_container);
			return it != entries.end() ? it->second.held : std::map<std::uint32_t, std::int64_t>{};
		}

		// Whether an item new to a container still finds a place in its listing.
		[[nodiscard]] bool HasPlace(std::uint32_t a_container, std::uint32_t a_item) const
		{
			const auto it = entries.find(a_container);
			return it != entries.end() && (it->second.held.contains(a_item) || it->second.held.size() < Protocol::MAX_STORAGE_STACKS);
		}

		// Somebody in the keeper's game who is no player took a_count of an item: no numbered change, and in no listing yet.
		void OthersTook(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count)
		{
			const auto it = entries.find(a_container);
			if (it == entries.end() || !it->second.fresh) {
				return;
			}
			if (const auto held = it->second.held.find(a_item); held != it->second.held.end() && (held->second -= a_count) <= 0) {
				it->second.held.erase(held);
			}
		}

		[[nodiscard]] std::size_t Size() const { return entries.size(); }

		// The owner table, for the games and the session file (in container order): the containers kept now.
		[[nodiscard]] std::vector<Protocol::StorageOwner> Owners() const
		{
			std::vector<Protocol::StorageOwner> out;
			out.reserve(entries.size());
			for (const auto& [container, entry] : entries) {
				out.push_back({ container, entry.keeper, entry.since });
			}
			return out;
		}

		// The containers given back and not claimed since, for the session file: each as an owner entry with no owner
		// (ownerId 0), since being the first change numbered after it was given back.
		[[nodiscard]] std::vector<Protocol::StorageOwner> GivenBack() const
		{
			std::vector<Protocol::StorageOwner> out;
			out.reserve(released.size());
			for (const auto& [container, at] : released) {
				out.push_back({ container, 0, at });
			}
			return out;
		}

		// The containers kept now that were kept before and given back, for the session file: as GivenBack has them. They go before
		// the owners there, so that what reads the entries in order (Restore, SessionBack) ends with who keeps each.
		[[nodiscard]] std::vector<Protocol::StorageOwner> ClaimedAgain() const
		{
			std::vector<Protocol::StorageOwner> out;
			for (const auto& [container, entry] : entries) {
				if (entry.from != 0) {
					out.push_back({ container, 0, entry.from });
				}
			}
			return out;
		}

		// An owner from the session file: stale until its keeper's world lists it again. One with no owner is a container
		// given back (GivenBack).
		void Restore(const Protocol::StorageOwner& a_owner)
		{
			if (Protocol::IsShareableRef(a_owner.container) && a_owner.ownerId == 0) {
				if (!entries.contains(a_owner.container) && (released.size() < maxContainers || released.contains(a_owner.container))) {
					released[a_owner.container] = a_owner.since;
				}
				return;
			}
			if (!Protocol::IsShareableRef(a_owner.container) || a_owner.ownerId == 0 || (entries.size() >= maxContainers && !entries.contains(a_owner.container))) {
				return;
			}
			const auto back = ReleasedAt(a_owner.container);  // (ClaimedAgain)
			entries[a_owner.container] = Entry{ .keeper = a_owner.ownerId, .since = a_owner.since, .from = back.value_or(0) };
			released.erase(a_owner.container);
		}

		void Clear()
		{
			entries.clear();
			released.clear();
			shorts.clear();
			reversed.clear();
			lastViewed.clear();
		}

	private:
		struct Entry
		{
			std::uint32_t                           keeper = 0;
			std::uint32_t                           since = 0;  // the first change numbered while kept (StorageOwner::since)
			std::uint32_t                           from = 0;   // a claim after it was given back: the first change numbered since then (BeforeClaim, Earlier)
			bool                                    fresh = false;
			std::uint8_t                            flags = 0;    // the listing's (Protocol::StorageListing::flags)
			std::map<std::uint32_t, std::int64_t>   held;     // item -> count, while fresh
			std::vector<std::uint32_t>              viewers;  // friends whose menu is open on it
		};

		// False when a take found less than it took (what is there is taken). a_in: past the most kinds too.
		static bool Move(Entry& a_entry, const Protocol::ContainerChange& a_change, bool a_in = false)
		{
			if (a_change.count > 0) {
				if (a_in || a_entry.held.contains(a_change.item) || a_entry.held.size() < Protocol::MAX_STORAGE_STACKS) {
					a_entry.held[a_change.item] += a_change.count;
				}
				return true;
			}
			const auto it = a_entry.held.find(a_change.item);
			const auto taken = -static_cast<std::int64_t>(a_change.count);
			if (it == a_entry.held.end()) {
				return taken == 0;
			}
			const bool enough = it->second >= taken;
			it->second -= (std::min)(it->second, taken);
			if (it->second == 0) {
				a_entry.held.erase(it);
			}
			return enough;
		}

		static Protocol::StorageListing Contents(std::uint32_t a_container, const Entry& a_entry, std::uint32_t a_next)
		{
			Protocol::StorageListing out{ a_container, a_next, {}, a_entry.flags };
			for (const auto& [item, count] : a_entry.held) {
				if (count > 0 && out.stacks.size() < Protocol::MAX_STORAGE_STACKS) {
					out.stacks.push_back({ item, static_cast<std::int32_t>((std::min<std::int64_t>)(count, Protocol::MAX_ITEM_COUNT)) });
				}
			}
			return out;
		}

		std::size_t                             maxContainers;
		std::map<std::uint32_t, Entry>          entries;
		std::map<std::uint32_t, std::uint32_t>  released;  // given back and not claimed since -> the first change numbered after (Release)
		struct Shortfall
		{
			std::uint32_t player = 0;   // whose take it was (0: a change by nobody)
			std::int32_t  missing = 0;
		};
		std::map<std::uint32_t, Shortfall>      shorts;  // numbered changes a shortfall was answered for (the oldest forgotten first; this run's)
		struct Reversal
		{
			std::uint32_t player = 0;
			std::int32_t  count = 0;  // what the undoing did to the true copy
		};
		std::map<std::uint32_t, Reversal>       reversed;    // friends' numbered moves the true copy undid (Settle), by index
		std::unordered_map<std::uint32_t, std::uint32_t> lastViewed;  // player -> the container they viewed last (this run)
	};
}
