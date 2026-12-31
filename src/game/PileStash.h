#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// The one pile of shared storage, a game's side (common/StoragePile.h is the server's: who has what share). What a friend's own
// copy of a shared container held goes into the host's, and comes back as they leave.
//
// This is the bookkeeping; StorageView::Client does the work with it (Client, "the one pile"). A stash of ours that went into the
// pile (a merge) is on its way until the server numbers or refuses it, like any move of ours. Numbered, it is in the session for
// every world of ours: one loaded from before it still has the stash, so there it goes again, and the pile stays as it is; what
// that world doesn't have of it (found, or put there, since that save) it owes, told with each settle: the server takes that
// much out of our share.
//
// Each world keeps its own count, by container and item, of what the pile's changes did in it (Balance): of our stash, what is in
// the pile; in the host's game, what of its containers came from it. The session tells its count with every world state
// (Protocol::PileTotals), and a world does what differs. So a save needs none of the changes it missed, and they may leave the
// session's log. A save with no count is from before the pile, or an older version wrote it over one that had it: the changes since
// go in as for any, and then the session's count is its own (adopt), as it is; nothing is taken or given for it.
//
// Kept free of the game so it can be tested.
namespace StorageView
{
	class PileStash
	{
	public:
		static constexpr std::size_t MAX_MARKS = 65536;  // of changes not in our world yet: a full session's log
		static constexpr std::size_t MAX_ON_WAY = 4 * Protocol::MAX_STORAGE_STACKS;
		static constexpr std::size_t MAX_BALANCES = 65536;  // past it none of our stash goes in any more

		struct Stack
		{
			std::uint32_t container = 0;
			std::uint32_t item = 0;
			std::int32_t  count = 0;

			bool operator==(const Stack&) const = default;
		};

		using Key = std::pair<std::uint32_t, std::uint32_t>;  // container, item

		// What the pile's changes did in our world to an item at a container.
		struct Balance
		{
			std::int64_t in = 0;    // of our stash in the pile (below 0: it was handed more than went in); the host's: of the chest, from the pile
			std::int32_t owed = 0;  // of our stash: how many of those our world could not give

			bool operator==(const Balance&) const = default;
		};
		using Balances = std::map<Key, Balance>;

		using Debt = Protocol::StorageSettle::Debt;

		// What the co-save keeps (StorageRecord.h).
		struct Kept
		{
			std::vector<Stack> onWay;
			Balances           balances;
			bool               counted = false;  // the balances are this world's count, also when there are none

			[[nodiscard]] bool Empty() const { return onWay.empty() && balances.empty() && !counted; }
			bool operator==(const Kept&) const = default;
		};

		// ---- the marks -------------------------------------------------------------------------------------------

		// Which of the changes to come are the pile's. A change's mark comes just before it, maybe again with a later world state.
		void Marks(const Protocol::PileMarks& a_marks)
		{
			for (const auto& mark : a_marks.entries) {
				if (marks.size() >= MAX_MARKS && !marks.contains(mark.index)) {
					marks.erase(marks.begin());
				}
				marks[mark.index] = mark;
				if (mark.kind == Protocol::PileKind::kBack) {
					backs[mark.index] = mark.playerId;
				}
			}
		}

		// The mark of the change that goes into our world now; those before it have gone in.
		[[nodiscard]] std::optional<Protocol::PileMark> Mark(std::uint32_t a_index)
		{
			marks.erase(marks.begin(), marks.lower_bound(a_index));
			const auto it = marks.find(a_index);
			return it != marks.end() ? std::optional{ it->second } : std::nullopt;
		}

		// Whether a change (it may have waited here since it was numbered) takes a share out of the pile.
		[[nodiscard]] bool IsBack(std::uint32_t a_index) const { return backs.contains(a_index); }
		// Whose share that is (0: it takes none out).
		[[nodiscard]] std::uint32_t BackOf(std::uint32_t a_index) const
		{
			const auto it = backs.find(a_index);
			return it != backs.end() ? it->second : 0;
		}
		[[nodiscard]] bool HasBacks() const { return !backs.empty(); }

		// ---- our stash on its way in -------------------------------------------------------------------------------

		[[nodiscard]] bool HasRoom(std::size_t a_stacks) const { return onWay.size() + a_stacks <= MAX_ON_WAY && balances.size() + a_stacks <= MAX_BALANCES; }
		void               Sent(const Stack& a_stack) { onWay.push_back({ a_stack, false }); }

		// The server's answer to one: true when it was on its way (from the world we have), and it is no longer.
		bool Answered(const Stack& a_stack)
		{
			const auto it = std::ranges::find(onWay, a_stack, &OnWay::stack);
			if (it == onWay.end()) {
				return false;
			}
			onWay.erase(it);
			return true;
		}

		// What is on its way into a container, by item: our copy shows it, the true copy hasn't got it.
		[[nodiscard]] std::map<std::uint32_t, std::int64_t> OnWayTo(std::uint32_t a_container) const
		{
			std::map<std::uint32_t, std::int64_t> out;
			for (const auto& [stack, asked] : onWay) {
				if (stack.container == a_container) {
					out[stack.item] += stack.count;
				}
			}
			return out;
		}

		// Our world asked the server for the session's changes: what was sent before that is answered by then, or never was
		// numbered (NeverNumbered).
		void Asked()
		{
			for (auto& entry : onWay) {
				entry.asked = true;
			}
		}

		// The changes asked for are all in: what was on its way before we asked and is still, the session doesn't have. Ours again.
		std::vector<Stack> NeverNumbered()
		{
			std::vector<Stack> out;
			std::erase_if(onWay, [&](const OnWay& a_entry) {
				if (a_entry.asked) {
					out.push_back(a_entry.stack);
				}
				return a_entry.asked;
			});
			return out;
		}

		// ---- done in the world we have -------------------------------------------------------------------------------

		// a_count more of our stash went into the pile (< 0: came back from it), or, in the host's game, into its containers.
		void In(const Key& a_key, std::int64_t a_count)
		{
			auto& balance = balances[a_key];
			balance.in += a_count;
			seen = true;
			Tidy(a_key);
		}

		// Of a stash that went in our world could not give a_count.
		void Owe(const Key& a_key, std::int64_t a_count)
		{
			if (a_count > 0) {
				auto& owed = balances[a_key].owed;
				owed = static_cast<std::int32_t>((std::min<std::int64_t>)(owed + a_count, Protocol::MAX_ITEM_COUNT));
			}
		}

		// A stash that went in turned out later to lack a_count (StashWorld::Later): never more than is still in.
		std::int64_t OweLate(const Key& a_key, std::int64_t a_count)
		{
			const auto it = balances.find(a_key);
			const auto n = it != balances.end() ? (std::min)(a_count, (std::max)(it->second.in, std::int64_t{ 0 }) - it->second.owed) : 0;
			Owe(a_key, n);
			return (std::max<std::int64_t>)(n, 0);
		}

		// Some of our stash came back (In first): our world owes no more than is still in. How much of what came back pays for that,
		// and never reaches our stash.
		std::int64_t Pay(const Key& a_key)
		{
			const auto it = balances.find(a_key);
			if (it == balances.end()) {
				return 0;
			}
			const auto owed = (std::min<std::int64_t>)(it->second.owed, (std::max)(it->second.in, std::int64_t{ 0 }));
			const auto paid = it->second.owed - owed;
			it->second.owed = static_cast<std::int32_t>(owed);
			Tidy(a_key);
			return paid;
		}

		// What our world owes, for the settle.
		[[nodiscard]] std::vector<Debt> Debts() const
		{
			std::vector<Debt> out;
			for (const auto& [key, balance] : balances) {
				if (balance.owed > 0 && out.size() < Protocol::MAX_STORAGE_LACKING) {
					out.push_back({ key.first, key.second, balance.owed });
				}
			}
			return out;
		}

		// The session's counts, a packet at a time: with the last one, what our world still has to do (> 0: into the pile).
		std::vector<Stack> Totals(const Protocol::PileTotals& a_totals)
		{
			for (const auto& entry : a_totals.entries) {
				told[{ entry.container, entry.item }] = entry.count;
			}
			if (!a_totals.last) {
				return {};
			}
			const auto all = std::exchange(told, {});
			seen = seen || !all.empty();
			if (std::exchange(adopt, false)) {
				std::erase_if(balances, [&](const auto& a_entry) { return !all.contains(a_entry.first); });
				for (const auto& [key, count] : all) {
					balances[key].in = count;  // (what it could not give of the changes that went in just now, it owes)
				}
				return {};
			}
			std::vector<Stack> out;
			const auto         differs = [&](const Key& a_key, std::int64_t a_count) {
				// (More than a stack can say is done in several.)
				for (auto left = a_count; left != 0;) {
					const auto n = std::clamp<std::int64_t>(left, -Protocol::MAX_ITEM_COUNT, Protocol::MAX_ITEM_COUNT);
					out.push_back({ a_key.first, a_key.second, static_cast<std::int32_t>(n) });
					left -= n;
				}
			};
			for (const auto& [key, count] : all) {
				const auto it = balances.find(key);
				differs(key, count - (it != balances.end() ? it->second.in : 0));
			}
			for (const auto& [key, balance] : balances) {
				if (!all.contains(key)) {
					differs(key, -balance.in);
				}
			}
			return out;
		}

		// The counts that come are for a world we no longer have.
		void NotOurs() { told.clear(); }

		// The session's log goes on from a_next, without what we have from there on (its host's game quit before saving it). (What
		// our world did there the session's counts, which come next, undo.)
		void Rewound(std::uint32_t a_next)
		{
			marks.erase(marks.lower_bound(a_next), marks.end());
			backs.erase(backs.lower_bound(a_next), backs.end());
		}

		// ---- the session, the save -------------------------------------------------------------------------------------

		// Another session's: nothing of the last one's is known here. What was on its way: ours again (should that session have
		// numbered it after all, rejoining it has our world do it again).
		std::vector<Stack> Forget()
		{
			Asked();
			auto out = NeverNumbered();
			marks.clear();
			backs.clear();
			balances.clear();
			told.clear();
			adopt = true;
			seen = false;
			return out;
		}

		void Load(const Kept& a_kept)
		{
			onWay.clear();
			marks.clear();
			backs.clear();
			balances.clear();
			told.clear();
			for (const auto& stack : a_kept.onWay) {
				if (HasRoom(1)) {
					onWay.push_back({ stack, true });
				}
			}
			balances = a_kept.balances;
			adopt = !a_kept.counted;
			seen = a_kept.counted;
		}

		[[nodiscard]] Kept Keep() const
		{
			Kept kept;
			for (const auto& entry : onWay) {
				kept.onWay.push_back(entry.stack);
			}
			if (!adopt) {
				kept.balances = balances;
				kept.counted = seen || !onWay.empty();
			}
			return kept;
		}

	private:
		void Tidy(const Key& a_key)
		{
			if (const auto it = balances.find(a_key); it != balances.end() && it->second == Balance{}) {
				balances.erase(it);
			}
		}

		struct OnWay
		{
			Stack stack;
			bool  asked = false;  // sent before our world's last request (Asked)
		};

		std::map<std::uint32_t, Protocol::PileMark> marks;
		std::map<std::uint32_t, std::uint32_t>      backs;  // every kBack marked, and whose share it is, also once in our world: the session's log bounds them
		std::deque<OnWay>                           onWay;
		Balances                                    balances;
		std::map<Key, std::int64_t>                 told;          // the session's counts, until their last packet
		bool                                        adopt = true;  // our world has no count of its own: the session's next one is it
		bool                                        seen = false;  // the pile ever did something here
	};
}
