#pragma once

#include "GearTable.h"
#include "Protocol.h"
#include "game/GiftBook.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// Weapons and armor in shared storage, a game's side: which gun moved, which stack to take one from, and the numbers a game and
// the session call them by (common/GearTable.h says what makes two guns the same thing, a class).
//
// The engine's event of a move names a base and a count, never the stack, and the stacks merge and get new numbers as they
// change. So a holder's stacks of the base are read before and after, and compared by how many there are of each class. A stack's
// number is good only until the inventory next changes: never keep one across frames.
//
// Kept free of the game so it can be tested (tests/GearStacksTests.cpp).
namespace GearStacks
{
	using Entry = Protocol::GearEntry;
	using Stack = GiftBook::Stack;  // one stack as the engine has it (Gifts.cpp reads them)

	// What a_stack is one of. Its name is as another game reads it, or that game would make another class of it.
	[[nodiscard]] inline Entry EntryOf(const Stack& a_stack)
	{
		return { .base = a_stack.base,
			.mods = a_stack.mods,
			.templateIndex = a_stack.templateIndex,
			.name = Protocol::AsRead(a_stack.name, Protocol::MAX_ITEM_NAME_LENGTH),
			.percent = GearTable::Percent(a_stack.health) };
	}

	// Whether the session may have it: what may be given (no quest's, no piece a friend lent, nothing made at runtime), and can be
	// sent whole. Anything else stays the player's own.
	[[nodiscard]] inline bool Shareable(const Stack& a_stack)
	{
		return GiftBook::Givable(a_stack) && GearTable::Valid(EntryOf(a_stack));
	}

	// a_stacks without the copies that stand for gifts (GiftBook::Client::CopiesAmong). None: one of them isn't there.
	[[nodiscard]] inline std::optional<std::vector<Stack>> WithoutCopies(std::vector<Stack> a_stacks, const std::vector<GiftBook::Class>& a_copies)
	{
		for (const auto& cls : a_copies) {
			const auto stack = std::ranges::find_if(a_stacks, [&](const Stack& a_stack) { return a_stack.count > 0 && Shareable(a_stack) && GiftBook::ClassOf(a_stack) == cls; });
			if (stack == a_stacks.end()) {
				return std::nullopt;
			}
			--stack->count;
		}
		return a_stacks;
	}

	// The same class as gifts have it.
	[[nodiscard]] inline GiftBook::Class GiftClassOf(const Entry& a_entry)
	{
		auto key = GearTable::KeyOf(a_entry);
		return { .base = key.base, .mods = std::move(key.mods), .name = std::move(key.name), .health = key.percent };
	}

	// How many of a_entry's class a_stacks hold that the session may have.
	[[nodiscard]] inline std::int64_t CountOf(const std::vector<Stack>& a_stacks, const Entry& a_entry)
	{
		std::int64_t count = 0;
		const auto   wanted = GearTable::KeyOf(a_entry);
		for (const auto& stack : a_stacks) {
			count += stack.count > 0 && Shareable(stack) && GearTable::KeyOf(EntryOf(stack)) == wanted ? stack.count : 0;
		}
		return count;
	}

	// What our game makes one of a_entry from.
	[[nodiscard]] inline Protocol::DroppedItem ItemOf(const Entry& a_entry)
	{
		Protocol::DroppedItem item;
		item.base = a_entry.base;
		item.count = 1;
		item.templateIndex = a_entry.templateIndex;
		item.mods = a_entry.mods;
		item.health = a_entry.percent < 0 ? -1.0f : static_cast<float>(a_entry.percent) / 100.0f;
		item.name = a_entry.name;
		return item;
	}

	// ---- which gun moved -----------------------------------------------------------------------------------

	// How many more (> 0) or fewer (< 0) a holder has of one class.
	struct Change
	{
		Entry        entry;
		bool         shareable = true;
		std::int64_t count = 0;

		bool operator==(const Change&) const = default;
	};

	struct Moved
	{
		std::vector<Change> changes;         // what the lists show, whether or not they agree with the event
		bool                agrees = false;  // they are that one move: only then do the changes say which gun it was
	};

	// What became of a holder's stacks of a_base between a_before and a_after, as an event says that a_count of it came (> 0) or
	// left (< 0). It agrees when the classes changed by just that many, all of them the same way. It doesn't when something else
	// happened too: several moves in one frame (add up their events and ask once), a gun that wore or was modded where it lay, one
	// swapped for another. An item that can't be shared is told apart from a shareable one of the same class (a quest's gun).
	[[nodiscard]] inline Moved Compare(const std::vector<Stack>& a_before, const std::vector<Stack>& a_after, std::uint32_t a_base, std::int64_t a_count)
	{
		std::map<std::pair<GearTable::Key, bool>, Change> sums;
		const auto                                        add = [&](const std::vector<Stack>& a_stacks, std::int64_t a_sign) {
			for (const auto& stack : a_stacks) {
				if (stack.base != a_base || stack.count <= 0) {
					continue;
				}
				auto       entry = EntryOf(stack);
				const bool shareable = Shareable(stack);
				auto&      sum = sums[{ GearTable::KeyOf(entry), shareable }];
				if (sum.entry.base == 0) {
					sum.entry = std::move(entry);  // the first one seen of a class is the one told, whole
					sum.shareable = shareable;
				}
				sum.count += a_sign * stack.count;
			}
		};
		add(a_before, -1);
		add(a_after, 1);

		Moved        out;
		std::int64_t total = 0;
		bool         came = false;
		bool         left = false;
		for (auto& [key, sum] : sums) {
			if (sum.count == 0) {
				continue;
			}
			total += sum.count;
			(sum.count > 0 ? came : left) = true;
			out.changes.push_back(std::move(sum));
		}
		out.agrees = total == a_count && !(came && left);
		return out;
	}

	// Which weapons or armor NPCs took out of a container our game keeps.
	struct NpcTake
	{
		std::vector<Change> taken;          // how many of each class (> 0), all of them something the session may have
		bool                known = false;  // false: several could be meant, so nothing is told, and it is logged
	};

	// Events said that NPCs took a_count of a_base between the two lists of all the container's stacks. a_alone: they moved it there and
	// nobody else. Then the lists say which, if they agree. Otherwise it is known only when all the base's stacks in both lists are one
	// class: told as another one, a gun nobody took would be put back, and the one that is gone wouldn't. Whose it was the server
	// knows (StoragePile::Book::OthersTook). One that can't be shared is known, and nothing to tell.
	[[nodiscard]] inline NpcTake TakenByNpcs(const std::vector<Stack>& a_before, const std::vector<Stack>& a_after, std::uint32_t a_base, std::int64_t a_count, bool a_alone)
	{
		NpcTake out;
		if (a_count <= 0) {
			return out;
		}
		if (auto moved = Compare(a_before, a_after, a_base, -a_count); a_alone && moved.agrees) {
			out.known = true;
			for (auto& change : moved.changes) {
				if (change.shareable) {
					change.count = -change.count;
					out.taken.push_back(std::move(change));
				}
			}
			return out;
		}
		std::optional<Change> only;
		for (const auto* stacks : { &a_before, &a_after }) {
			for (const auto& stack : *stacks) {
				if (stack.base != a_base || stack.count <= 0) {
					continue;
				}
				Change one{ EntryOf(stack), Shareable(stack), a_count };
				if (only && (only->shareable != one.shareable || GearTable::KeyOf(only->entry) != GearTable::KeyOf(one.entry))) {
					return out;
				}
				if (!only) {
					only = std::move(one);
				}
			}
		}
		out.known = only.has_value();
		if (only && only->shareable) {
			out.taken.push_back(std::move(*only));
		}
		return out;
	}

	// ---- which stack to take from --------------------------------------------------------------------------

	struct Part
	{
		std::uint32_t stack = 0;  // its place in the list, the engine's stack number
		std::int32_t  count = 0;

		bool operator==(const Part&) const = default;
	};

	// The stacks that a_count of a_entry's class come out of, and how many of each; empty when there are fewer. DropBook::PickStack
	// for shared storage: the condition counts too, and a gun is never taken for another of its base, a plain one no less.
	// a_stacks are all of the base's, in the engine's order. One that can't be shared is never taken, a worn one only when the
	// others aren't enough (as GiftBook::Pick). The numbers all hold for one removal: the first one taken may move the rest.
	[[nodiscard]] inline std::vector<Part> Pick(const std::vector<Stack>& a_stacks, const Entry& a_entry, std::int32_t a_count)
	{
		std::vector<Part> out;
		auto              left = a_count;
		const auto        wanted = GearTable::KeyOf(a_entry);
		for (const bool worn : { false, true }) {
			for (std::size_t i = 0; i < a_stacks.size() && left > 0; ++i) {
				const auto& stack = a_stacks[i];
				if (stack.count <= 0 || stack.equipped != worn || !Shareable(stack) || GearTable::KeyOf(EntryOf(stack)) != wanted) {
					continue;
				}
				const auto taken = (std::min)(stack.count, left);
				out.push_back({ static_cast<std::uint32_t>(i), taken });
				left -= taken;
			}
		}
		return left == 0 ? out : std::vector<Part>{};
	}

	// ---- what a gun is called ------------------------------------------------------------------------------

	// Our own numbers, which our messages have, and the session's, which the server's have, our own move told back to us too. Both
	// look alike where a message has an item (Protocol::IsGearNumber), so which one it is goes by who sent it. Both start afresh
	// with each hello.
	class Names
	{
	public:
		// Our number for a_entry's class, as our messages have it: a new one if we haven't named it since the hello. 0: it can't be
		// shared, or all our numbers are given. What TakeUnsent gives goes out before a message with the number does.
		[[nodiscard]] std::uint32_t Own(const Entry& a_entry) { return own.Number(a_entry); }
		[[nodiscard]] std::uint32_t Own(const Stack& a_stack) { return Shareable(a_stack) ? own.Number(EntryOf(a_stack)) : 0; }

		// The names not sent yet, in order, a packet each.
		[[nodiscard]] std::vector<Protocol::GearNames> TakeUnsent()
		{
			std::vector<Protocol::GearNames> out;
			const std::span                  all{ own.Entries() };
			while (sent < all.size()) {
				const auto some = all.subspan(sent, (std::min)(all.size() - sent, Protocol::MAX_GEAR_PER_PACKET));
				out.push_back({ .first = static_cast<std::uint32_t>(sent + 1), .entries = { some.begin(), some.end() } });
				sent += some.size();
			}
			return out;
		}

		// The server says what numbers of the session's stand for. It tells each once, and a number never changes: one told again
		// keeps what it stood for.
		void Learn(const Protocol::GearNumbers& a_numbers)
		{
			for (const auto& [number, entry] : a_numbers.entries) {
				if (session.try_emplace(number, entry).second) {
					numbers.try_emplace(GearTable::KeyOf(entry), number);
				}
			}
		}

		// What a number of the session's stands for; null: we weren't told.
		[[nodiscard]] const Entry* Find(std::uint32_t a_session) const
		{
			const auto it = session.find(a_session);
			return it != session.end() ? &it->second : nullptr;
		}

		// What a number of our own stands for on this connection; null: we never named it.
		[[nodiscard]] const Entry* FindOwn(std::uint32_t a_own) const { return own.Find(a_own); }

		// The session's number for a gun; 0: we weren't told of one.
		[[nodiscard]] std::uint32_t SessionOf(const Entry& a_entry) const
		{
			const auto it = numbers.find(GearTable::KeyOf(a_entry));
			return it != numbers.end() ? it->second : 0;
		}

		// The session's number for one of our own, and back. 0: not known, or we never named it.
		[[nodiscard]] std::uint32_t ToSession(std::uint32_t a_own) const
		{
			const auto entry = own.Find(a_own);
			return entry ? SessionOf(*entry) : 0;
		}
		[[nodiscard]] std::uint32_t ToOwn(std::uint32_t a_session)
		{
			const auto entry = Find(a_session);
			return entry ? own.Number(*entry, false) : 0;
		}

		// We say hello: the server knows none of our names, and tells its own again.
		void Hello() { *this = Names{}; }

	private:
		GearTable::Table                        own;       // the place of a class in it is our number for it (Protocol::OwnGearItem)
		std::size_t                             sent = 0;  // of our own
		std::map<std::uint32_t, Entry>          session;   // the session's number -> what it stands for
		std::map<GearTable::Key, std::uint32_t> numbers;   // ... and back
	};
}
