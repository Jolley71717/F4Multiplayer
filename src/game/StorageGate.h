#pragma once

#include "Protocol.h"
#include "game/GearStacks.h"
#include "game/GiftBook.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

// Our player's moves at a container of shared storage, asked about before the engine makes them: whether the container is shut to
// them (its owner says who may use it, kStorageAccess), and which weapon or armor a move took (GearStacks.h). A courtesy: it saves
// the player a move that would be undone, and the server decides all the same. All of a move is refused or none of it.
//
// Kept free of the game so it can be tested (tests/StorageGateTests.cpp); StorageGuard.h is its engine.
namespace StorageGate
{
	struct Facts
	{
		bool sharing = false;  // shared storage is on in our session
		bool shut = false;     // the container has a rule, and our player isn't among those it lets in
		bool gear = false;     // weapons and armor are in the shared pile
		bool kept = false;     // the container is one of the pile's
	};

	// A game's half of weapons and armor in the pile, as the session's rules ask it. on: it counts them in the containers, tells their
	// moves and reads them before and after. open: those put into a container of the pile go in, otherwise they are gifts there. With
	// the rule off in a session that has some, the host's game alone goes on counting, until each friend has theirs back.
	struct GearHalf
	{
		bool on = false;
		bool open = false;

		[[nodiscard]] static constexpr GearHalf Of(const Protocol::SessionRules& a_rules, bool a_hosting)
		{
			const bool open = a_rules.KeepsStorage() && a_rules.storageGear;
			return { open || (a_rules.KeepsStorage() && a_hosting && a_rules.gearKept), open };
		}

		bool operator==(const GearHalf&) const = default;
	};

	enum class Answer : std::uint8_t
	{
		kRun,       // the engine's move, as if we weren't there
		kRunNoted,  // the same, with the container's weapons and armor read before and after
		kRefuse,    // nothing moves
	};

	// Take or put alike: whoever may not take from a container may not put into it either.
	[[nodiscard]] constexpr Answer Judge(const Facts& a_facts)
	{
		if (!a_facts.sharing) {
			return Answer::kRun;  // its rules are kept, and do nothing
		}
		if (a_facts.shut) {
			return Answer::kRefuse;
		}
		return a_facts.gear && a_facts.kept ? Answer::kRunNoted : Answer::kRun;
	}

	// Whether a fighting NPC who looks for a better weapon passes over what lies in the container: it takes whatever suits it, a friend's
	// too. Only where weapons are in the pile, and shut or not, as it is no player's move.
	[[nodiscard]] constexpr bool PassedOver(const Facts& a_facts) { return a_facts.sharing && a_facts.gear && a_facts.kept; }

	// What we know of the containers. A container the server never spoke of is everyone's.
	class Containers
	{
	public:
		void Take(const Protocol::StorageAccessRight& a_right)
		{
			if (a_right.mayUse) {
				shut.erase(a_right.container);
			} else {
				shut.insert(a_right.container);
			}
		}

		void Keep(std::uint32_t a_container, bool a_kept)
		{
			if (a_kept) {
				kept.insert(a_container);
			} else {
				kept.erase(a_container);
			}
		}

		// The session is over: the next one says its own.
		void Clear()
		{
			ForgetKept();
			shut.clear();
		}
		// The owner table comes again; the rules don't (the session started or stopped keeping storage as it runs).
		void ForgetKept() { kept.clear(); }

		[[nodiscard]] bool AnyKept() const { return !kept.empty(); }
		[[nodiscard]] const std::set<std::uint32_t>& Kept() const { return kept; }
		[[nodiscard]] bool IsKept(std::uint32_t a_container) const { return kept.contains(a_container); }

		[[nodiscard]] Facts Of(std::uint32_t a_container, bool a_sharing, bool a_gear) const
		{
			return { .sharing = a_sharing, .shut = shut.contains(a_container), .gear = a_gear, .kept = kept.contains(a_container) };
		}

	private:
		std::set<std::uint32_t> shut;
		std::set<std::uint32_t> kept;
	};

	// Whether to tell the player that a container is shut to them: not again for each press at the same one.
	class Told
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr auto AGAIN_AFTER = std::chrono::seconds{ 5 };

		[[nodiscard]] bool Tell(std::uint32_t a_container, Clock::time_point a_now)
		{
			if (at && container == a_container && a_now - *at < AGAIN_AFTER) {
				return false;
			}
			container = a_container;
			at = a_now;
			return true;
		}

	private:
		std::uint32_t                    container = 0;
		std::optional<Clock::time_point> at;
	};

	// One move of the engine's at a container: what it held of weapons and armor before and after, and the engine's own events in
	// between. All of it is read within the move, so nothing else's changes are in it but what the move itself set off.
	struct Note
	{
		struct Event
		{
			std::uint32_t item = 0;
			std::int32_t  count = 0;     // into the container; out of it below 0
			bool          gear = false;  // a weapon or armor; ammo and the like go by their base alone
		};

		using Stacks = std::optional<std::vector<GiftBook::Stack>>;

		std::uint32_t      container = 0;
		std::uint32_t      base = 0;  // the one whose stacks were read; 0: all of them
		Stacks             before;    // null: it couldn't be read
		Stacks             after;
		std::vector<Event> events;
	};

	// What of a move's stacks has to be kept until the main thread looks at it: a take all makes a move for each item, in one frame, and
	// all of a full chest twice for each would be a lot. What both lists begin and end with alike says nothing of the move.
	inline void Trim(Note& a_note)
	{
		if (!a_note.before || !a_note.after) {
			return;
		}
		auto& before = *a_note.before;
		auto& after = *a_note.after;
		const auto [from, to] = std::ranges::mismatch(before, after);
		before.erase(before.begin(), from);
		after.erase(after.begin(), to);
		while (!before.empty() && !after.empty() && before.back() == after.back()) {
			before.pop_back();
			after.pop_back();
		}
		before.shrink_to_fit();
		after.shrink_to_fit();
	}

	struct Settled
	{
		std::uint32_t     base = 0;
		std::int64_t      count = 0;  // what the events said
		GearStacks::Moved moved;      // which it was, if it agrees. If not, nobody knows, and nothing may be taken away for it.

		// The one class that moved, all of it something the session may have.
		[[nodiscard]] const GearStacks::Change* One() const
		{
			return moved.agrees && moved.changes.size() == 1 && moved.changes.front().shareable ? &moved.changes.front() : nullptr;
		}
	};

	// What a move did, base by base: one for each weapon or armor that an event named or whose stacks changed. Null: the
	// container couldn't be read, so nothing is known of what moved.
	[[nodiscard]] inline std::optional<std::vector<Settled>> Settle(const Note& a_note)
	{
		if (!a_note.before || !a_note.after) {
			return std::nullopt;
		}
		std::map<std::uint32_t, std::int64_t> bases;
		for (const auto* stacks : { &*a_note.before, &*a_note.after }) {
			for (const auto& stack : *stacks) {
				bases.try_emplace(stack.base, 0);
			}
		}
		std::set<std::uint32_t> named;
		for (const auto& event : a_note.events) {
			if (event.gear) {
				bases[event.item] += event.count;
				named.insert(event.item);
			}
		}
		std::vector<Settled> out;
		for (const auto& [base, count] : bases) {
			auto moved = GearStacks::Compare(*a_note.before, *a_note.after, base, count);
			if (a_note.base != 0 && base != a_note.base) {
				moved.agrees = false;  // something the move set off took it along, and its stacks weren't read
			}
			if (named.contains(base) || !moved.changes.empty()) {
				out.push_back({ base, count, std::move(moved) });
			}
		}
		return out;
	}
	// What the session may be told of a move: each class that moved and how many of it, into the container or out of it (below 0).
	struct Outcome
	{
		std::vector<GearStacks::Change> moves;
		std::size_t                     unknown = 0;  // bases of which it isn't known what moved
		bool                            relist = false;
	};

	// Only what is known: a move of which it isn't known what it took is told as nothing, so no guess of ours comes off somebody's
	// share. The container is listed again then, which says what is there now. What the session can't have (a quest's gun) is known, and
	// not told.
	[[nodiscard]] inline Outcome OutcomeOf(const std::optional<std::vector<Settled>>& a_settled)
	{
		Outcome out;
		if (!a_settled) {
			out.unknown = 1;
		} else {
			for (const auto& one : *a_settled) {
				if (!one.moved.agrees) {
					++out.unknown;
					continue;
				}
				for (const auto& change : one.moved.changes) {
					if (change.shareable) {
						out.moves.push_back(change);
					}
				}
			}
		}
		out.relist = out.unknown != 0;
		return out;
	}
}
