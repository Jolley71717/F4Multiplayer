#pragma once

#include "SessionFile.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// Who may use a container of the shared pile (common/StoragePile.h), by the identity a player says hello with, never by player id: a
// new character on the same PC, or the same person under another id, has the access of that identity. A container without an entry is
// everybody's. This only knows who may; the server asks it at each view, move, stash and gift, and hands out the share of whoever may
// not (server/ServerStorage.cpp). The rules are specs/tla/README.md's, "who may use a container".
namespace StorageAccess
{
	using SessionFile::Access;
	using SessionFile::AccessMode;

	enum class Set : std::uint8_t
	{
		kSet,      // as asked
		kSame,     // it was so already
		kNotOwner, // only its owner changes it
		kFull,     // no room for another container with a rule
		kTooMany,  // more chosen than one may have
	};

	class Book
	{
	public:
		explicit Book(std::size_t a_most = SessionFile::MAX_ACCESS, std::size_t a_mostChosen = SessionFile::MAX_ACCESS_CHOSEN) :
			most(a_most), mostChosen(a_mostChosen)
		{}

		[[nodiscard]] const Access* Find(std::uint32_t a_container) const
		{
			const auto it = std::ranges::lower_bound(entries, a_container, {}, &Access::container);
			return it != entries.end() && it->container == a_container ? &*it : nullptr;
		}

		// a_identity 0: a player whose game gave none, who can't be told from another, so is nobody's choice.
		[[nodiscard]] bool May(std::uint32_t a_container, std::uint64_t a_identity) const
		{
			const auto entry = Find(a_container);
			return !entry || (a_identity != 0 && (a_identity == entry->owner || std::ranges::binary_search(entry->chosen, a_identity)));
		}

		// Who may change it: the entry's owner, or a_else (the host) while it has none.
		[[nodiscard]] std::uint64_t OwnerOf(std::uint32_t a_container, std::uint64_t a_else) const
		{
			const auto entry = Find(a_container);
			return entry ? entry->owner : a_else;
		}

		// a_by says who may use a_container: everybody (no mode), those chosen, or itself alone. a_host owns what has no entry. The
		// changes are to those chosen before (none after another mode); the owner among them is passed over, as it always may. All of
		// it is done or nothing: what doesn't fit is refused, never cut.
		Set Change(std::uint64_t a_by, std::uint64_t a_host, std::uint32_t a_container, std::optional<AccessMode> a_mode, std::span<const std::pair<std::uint64_t, bool>> a_changes = {})
		{
			const auto owner = OwnerOf(a_container, a_host);
			if (a_by == 0 || a_by != owner) {
				return Set::kNotOwner;
			}
			const auto it = std::ranges::lower_bound(entries, a_container, {}, &Access::container);
			const bool has = it != entries.end() && it->container == a_container;
			if (!a_mode) {
				if (!has) {
					return Set::kSame;
				}
				entries.erase(it);
				return Set::kSet;
			}
			Access now{ a_container, owner, *a_mode, {} };
			if (*a_mode == AccessMode::kChosen) {
				if (has) {
					now.chosen = it->chosen;
				}
				for (const auto& [identity, chosen] : a_changes) {
					const auto at = std::ranges::lower_bound(now.chosen, identity);
					const bool there = at != now.chosen.end() && *at == identity;
					if (identity == 0 || identity == owner || there == chosen) {
						continue;
					}
					if (chosen) {
						now.chosen.insert(at, identity);
					} else {
						now.chosen.erase(at);
					}
				}
				if (now.chosen.size() > mostChosen) {
					return Set::kTooMany;
				}
			}
			if (has) {
				if (*it == now) {
					return Set::kSame;
				}
				*it = std::move(now);
				return Set::kSet;
			}
			if (entries.size() >= most) {
				return Set::kFull;
			}
			entries.insert(it, std::move(now));
			return Set::kSet;
		}

		// Another player's game keeps a_container now (the session went to another PC): what was a_from's as its keeper is a_to's.
		// One a friend owns stays theirs. True when it changed.
		bool HandOver(std::uint32_t a_container, std::uint64_t a_from, std::uint64_t a_to)
		{
			const auto it = std::ranges::lower_bound(entries, a_container, {}, &Access::container);
			if (it == entries.end() || it->container != a_container || a_to == 0 || a_from == a_to || it->owner != a_from) {
				return false;
			}
			it->owner = a_to;
			std::erase(it->chosen, a_to);
			return true;
		}

		[[nodiscard]] bool                       Any() const { return !entries.empty(); }
		[[nodiscard]] const std::vector<Access>& All() const { return entries; }  // ascending by container, as the session file has them
		void                                     Restore(std::vector<Access> a_entries) { entries = std::move(a_entries); }
		void                                     Clear() { entries.clear(); }

	private:
		std::vector<Access> entries;
		std::size_t         most;
		std::size_t         mostChosen;
	};
}
