#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

// The one pile of shared storage, a game's side (common/StoragePile.h is the server's: who has what share). What a friend's own
// copy of a shared container held goes into the host's, and comes back as they leave.
//
// This is the bookkeeping; StorageView::Client does the work with it (Client, "the one pile"). A stash of ours that went into the
// pile (a merge) is on its way until the server numbers or refuses it, like any move of ours. Numbered, it is in the log for
// every world of ours: one loaded from before it still has the stash, so there it goes again, and the pile stays as it is; what
// that world doesn't have of it (found, or put there, since that save) is a debt, told with each settle: the server takes that
// much out of our share. A share handed back (a give) is a numbered change too, done in every world that lacks it.
//
// Kept free of the game so it can be tested.
namespace StorageView
{
	class PileStash
	{
	public:
		static constexpr std::size_t MAX_MARKS = 65536;  // of changes not in our world yet: a full session's log
		static constexpr std::size_t MAX_ON_WAY = 4 * Protocol::MAX_STORAGE_STACKS;
		static constexpr std::size_t MAX_DEBTS = Protocol::MAX_STORAGE_LACKING;
		static constexpr std::size_t MAX_DONE = 1024;  // the latest merges and gives remembered, should the session's log lose them

		struct Stack
		{
			std::uint32_t container = 0;
			std::uint32_t item = 0;
			std::int32_t  count = 0;

			bool operator==(const Stack&) const = default;
		};

		// What a merge or a give did to our stash in the world we have: < 0 out of it, > 0 into it.
		struct Did
		{
			std::uint32_t index = 0;
			Stack         stack;

			bool operator==(const Did&) const = default;
		};

		using Debt = Protocol::StorageSettle::Debt;

		// What the co-save keeps (StorageRecord.h).
		struct Kept
		{
			std::vector<Stack> onWay;
			std::vector<Debt>  debts;
			std::vector<Did>   did;

			[[nodiscard]] bool Empty() const { return onWay.empty() && debts.empty() && did.empty(); }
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
					backs.insert(mark.index);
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
		[[nodiscard]] bool HasBacks() const { return !backs.empty(); }

		// ---- our stash on its way in -------------------------------------------------------------------------------

		[[nodiscard]] bool HasRoom(std::size_t a_stacks) const { return onWay.size() + a_stacks <= MAX_ON_WAY; }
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

		void Done(const Did& a_did)
		{
			if (a_did.stack.count == 0) {
				return;
			}
			did[a_did.index] = a_did.stack;
			if (did.size() > MAX_DONE) {
				did.erase(did.begin());
			}
		}

		// Our world could not give a_count of our merge a_index.
		void Owe(std::uint32_t a_index, std::int32_t a_count)
		{
			if (a_count > 0) {
				if (debts.size() >= MAX_DEBTS) {
					debts.erase(debts.begin());
				}
				debts[a_index] = a_count;
			}
		}

		// The debts of the merges numbered from a_from up to a_next, for the settle.
		[[nodiscard]] std::vector<Debt> Debts(std::uint32_t a_from, std::uint32_t a_next) const
		{
			std::vector<Debt> out;
			for (auto it = debts.lower_bound(a_from); it != debts.end() && it->first < a_next; ++it) {
				out.push_back({ it->first, it->second });
			}
			return out;
		}

		// The session's log goes on from a_next, without what we have from there on (its host's game quit before saving it): what
		// those merges took from our stash and those gives put there, to be undone.
		std::vector<Stack> Rewound(std::uint32_t a_next)
		{
			std::vector<Stack> undo;
			for (auto it = did.lower_bound(a_next); it != did.end(); ++it) {
				undo.push_back({ it->second.container, it->second.item, -it->second.count });
			}
			did.erase(did.lower_bound(a_next), did.end());
			debts.erase(debts.lower_bound(a_next), debts.end());
			marks.erase(marks.lower_bound(a_next), marks.end());
			backs.erase(backs.lower_bound(a_next), backs.end());
			return undo;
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
			did.clear();
			debts.clear();
			return out;
		}

		void Load(const Kept& a_kept)
		{
			onWay.clear();
			marks.clear();
			backs.clear();
			did.clear();
			debts.clear();
			for (const auto& stack : a_kept.onWay) {
				if (HasRoom(1)) {
					onWay.push_back({ stack, true });
				}
			}
			for (const auto& debt : a_kept.debts) {
				Owe(debt.index, debt.count);
			}
			for (const auto& entry : a_kept.did) {
				Done(entry);
			}
		}

		[[nodiscard]] Kept Keep() const
		{
			Kept kept;
			for (const auto& entry : onWay) {
				kept.onWay.push_back(entry.stack);
			}
			for (const auto& [index, count] : debts) {
				kept.debts.push_back({ index, count });
			}
			for (const auto& [index, stack] : did) {
				kept.did.push_back({ index, stack });
			}
			return kept;
		}

	private:
		struct OnWay
		{
			Stack stack;
			bool  asked = false;  // sent before our world's last request (Asked)
		};

		std::map<std::uint32_t, Protocol::PileMark> marks;
		std::set<std::uint32_t>                     backs;  // every kBack marked, also once in our world: the session's log bounds them
		std::deque<OnWay>                           onWay;
		std::map<std::uint32_t, std::int32_t>       debts;  // our merges -> what our world could not give
		std::map<std::uint32_t, Stack>              did;    // our merges and gives -> what they did to our stash here
	};
}
