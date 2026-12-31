#pragma once

#include "Protocol.h"
#include "game/GearStacks.h"
#include "game/GearWire.h"
#include "game/LootSync.h"
#include "game/StorageGate.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

// Weapons and armor that moved at a container of the pile with no note of ours (StorageGate::Note): an NPC took one, a companion our
// player told to loot it, a script. The engine's event names the base and who has it now, not which one it was. The host's game knows
// what each container held when it last looked, and what our player's noted moves did there since: what is missing beyond that is the
// one. Where more than one could be meant nothing is told of it, it is counted, and the container is listed again.
//
// Kept free of the game so it can be tested (tests/StorageGearPlayTests.cpp, tests/GearAtTheWireTests.cpp); StorageGuard is its engine.
namespace PileStacks
{
	using Stacks = std::vector<GearStacks::Stack>;

	enum class By : std::uint8_t
	{
		kPlayer,
		kCompanion,  // our player's: what it takes is the session's, as our player's own takes are
		kNpc,        // no player and nobody's companion: friends' shares are put back (kReportOthersTook)
		kOther,      // a script's move to nowhere, another container, a friend's companion
	};

	// The events, summed: for a container and a base, who gave or got how many.
	class Events
	{
	public:
		struct Sum
		{
			std::int64_t in = 0;
			std::int64_t out = 0;
		};
		using Bases = std::map<std::uint32_t, std::map<std::uint32_t, Sum>>;  // base -> who (0: nobody) -> how many

		// a_count: into the container (> 0) or out of it.
		void Moved(std::uint32_t a_container, std::uint32_t a_base, std::int64_t a_count, std::uint32_t a_who)
		{
			auto& sum = at[a_container][a_base][a_who];
			(a_count > 0 ? sum.in : sum.out) += a_count > 0 ? a_count : -a_count;
		}
		// More moved there than was kept of: nothing of it is known.
		void Lost(std::uint32_t a_container)
		{
			at[a_container];
			lost.insert(a_container);
		}

		[[nodiscard]] bool               At(std::uint32_t a_container) const { return at.contains(a_container); }
		[[nodiscard]] bool               IsLost(std::uint32_t a_container) const { return lost.contains(a_container); }
		[[nodiscard]] const auto&        All() const { return at; }

	private:
		std::map<std::uint32_t, Bases> at;
		std::set<std::uint32_t>        lost;
	};

	struct Told
	{
		std::vector<LootSync::Move> moves;           // by our own numbers, each with its taker
		std::int64_t                npcKnown = 0;    // weapons and armor NPCs took of which it is known which they were...
		std::int64_t                npcUnknown = 0;  // ...and of which it isn't: nobody's share is paid back for them
		std::int64_t                unknown = 0;     // the same of our player's and our companion's moves
		bool                        again = false;   // the container is to be listed again
	};

	// What of the events at a_container can be told. a_before: what it held when we last looked; a_after: what it holds now (null: not
	// known). a_notes: our player's noted moves there in between. a_gift: whether a gift of that kind lies there (GearMoves::Of).
	[[nodiscard]] inline Told Of(std::uint32_t a_container, const Events::Bases& a_events, const Stacks* a_before, const Stacks* a_after, std::span<const StorageGate::Note> a_notes,
		const std::function<By(std::uint32_t)>& a_by, GearWire::Wire& a_wire, const std::function<bool(const GearStacks::Entry&)>& a_gift)
	{
		Told out;
		for (const auto& [base, people] : a_events) {
			struct Group
			{
				std::int64_t  count = 0;
				std::uint32_t who = 0;
			};
			std::map<std::pair<By, bool>, Group> groups;  // who, and whether it is a put
			std::int64_t                         net = 0;
			for (const auto& [who, sum] : people) {
				const auto by = who == 0 ? By::kOther : a_by(who);
				for (const auto& [put, count] : { std::pair{ true, sum.in }, std::pair{ false, sum.out } }) {
					if (count > 0) {
						auto& group = groups[{ by, put }];
						group.count += count;
						group.who = who;
						net += put ? count : -count;
					}
				}
			}

			// What a note says came is put on the other side of the scales, and what it says left on this one.
			Stacks     before;
			Stacks     after;
			bool       readable = a_before && a_after;
			const auto add = [&](Stacks& a_to, const Stacks& a_from) {
				std::ranges::copy_if(a_from, std::back_inserter(a_to), [&](const auto& a_stack) { return a_stack.base == base && a_stack.count > 0; });
			};
			if (readable) {
				add(before, *a_before);
				add(after, *a_after);
			}
			for (const auto& note : a_notes) {
				if (note.container != a_container) {
					continue;
				}
				if (note.base != 0 && note.base != base) {
					// Its stacks of this base weren't read: only if the move set nothing off with them.
					readable = readable && !std::ranges::contains(note.events, base, &StorageGate::Note::Event::item);
				} else if (note.before && note.after) {
					add(before, *note.after);
					add(after, *note.before);
				} else {
					readable = false;
				}
			}
			// All that is missing has to be what the events say, no more and no less: else something moved that we haven't heard of yet, or
			// what we last saw was without it already.
			const auto total = [](const Stacks& a_stacks) {
				std::int64_t sum = 0;
				for (const auto& stack : a_stacks) {
					sum += stack.count;
				}
				return sum;
			};
			readable = readable && total(after) - total(before) == net;

			for (const auto& [kind, group] : groups) {
				const auto [by, put] = kind;
				if (by == By::kOther || (put && by != By::kPlayer)) {
					out.again = true;  // nobody's move the session hears of: the listing says what is there
					continue;
				}
				std::vector<GearStacks::Change> changes;
				bool                            known = false;
				if (readable && put) {
					auto moved = GearStacks::Compare(before, after, base, group.count);
					known = groups.size() == 1 && moved.agrees;
					changes = std::move(moved.changes);
				} else if (readable) {
					auto take = GearStacks::TakenByNpcs(before, after, base, group.count, groups.size() == 1);
					known = take.known;
					changes = std::move(take.taken);
				}
				std::vector<LootSync::Move> moves;
				for (const auto& change : changes) {
					if (!known || !change.shareable) {
						continue;
					}
					const auto number = a_gift(change.entry) ? 0 : a_wire.Number(change.entry);
					if (number == 0 || change.count > Protocol::MAX_ITEM_COUNT) {
						known = false;
						continue;
					}
					moves.push_back({ a_container, number, static_cast<std::int32_t>(put ? change.count : -change.count), by == By::kPlayer ? 0 : group.who });
				}
				if (known) {
					out.moves.insert(out.moves.end(), moves.begin(), moves.end());
				}
				if (by == By::kNpc) {
					(known ? out.npcKnown : out.npcUnknown) += group.count;
				} else if (!known) {
					out.unknown += group.count;
				}
				out.again = out.again || !known || by == By::kNpc;
			}
		}
		return out;
	}

	// The main thread's: what each container our game keeps held when we last looked. In a friend's game nothing.
	class Book
	{
	public:
		using Read = std::function<std::optional<Stacks>(std::uint32_t)>;

		// It was looked at. Null: it couldn't be read, so what moves there next isn't known.
		void Keep(std::uint32_t a_container, std::optional<Stacks> a_stacks)
		{
			if (a_stacks) {
				kept.insert_or_assign(a_container, std::move(*a_stacks));
			} else {
				kept.erase(a_container);
			}
		}
		void Clear() { kept.clear(); }

		[[nodiscard]] std::size_t Size() const { return kept.size(); }

		// What a_events and a_notes (all since the last call) say, container by container; each is looked at again for the next.
		[[nodiscard]] std::map<std::uint32_t, Told> Take(const Events& a_events, std::span<const StorageGate::Note> a_notes, const Read& a_read, const std::function<By(std::uint32_t)>& a_by,
			GearWire::Wire& a_wire, const std::function<bool(std::uint32_t, const GearStacks::Entry&)>& a_gift)
		{
			std::map<std::uint32_t, Told> out;
			for (const auto& [container, bases] : a_events.All()) {
				auto       now = a_read(container);
				const auto was = kept.find(container);
				auto&      told = out[container];
				told = Of(container, bases, was != kept.end() && !a_events.IsLost(container) ? &was->second : nullptr, now ? &*now : nullptr, a_notes, a_by, a_wire,
					[&](const auto& a_entry) { return a_gift(container, a_entry); });
				told.again = told.again || a_events.IsLost(container);
				Keep(container, std::move(now));
			}
			for (const auto& note : a_notes) {
				if (kept.contains(note.container) && !a_events.At(note.container)) {
					Keep(note.container, a_read(note.container));
				}
			}
			return out;
		}

	private:
		std::map<std::uint32_t, Stacks> kept;
	};
}
