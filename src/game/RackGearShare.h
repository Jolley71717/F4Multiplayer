#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// The armor on armor racks, across games (docs/DESIGN.md, "Armor racks"): the rules, free of the game so they can be tested.
// WorkshopRacks.cpp does them in the game.
//
// A rack's armor is its builder's alone. Their game says what each of its own racks wears (Reporter), and a friend's copy of
// the rack is dressed in copies of it, to be looked at (Heard, Dressed). Nobody gets anything from a copy, so the same armor
// is never with two players:
//  - a copy is dressed only while it is shut and alive, and emptied, or taken away and made again, when it is not;
//  - what gets out of it all the same is taken back from whoever has it, but only that (Judge);
//  - what someone puts into one, dressed or bare, goes back to them before the copy is next emptied (Moves, JudgeReturn);
//  - no save holds a dressed copy (BeforeSave), nor the record its cell's unload writes of one (Gone).
namespace RackGearShare
{
	using Clock = std::chrono::steady_clock;
	using Entry = Protocol::RackGear;

	inline constexpr auto        LOOK_EVERY = std::chrono::seconds(1);     // how often our own racks are read
	inline constexpr auto        SAY_ALL_EVERY = std::chrono::seconds(60); // all of them said again now and then
	inline constexpr std::size_t MAX_RACKS = 256;                          // racks kept for one player, ours or a friend's
	inline constexpr auto        DRESS_GAP = std::chrono::seconds(1);      // between two dressings of one copy
	inline constexpr int         MAX_TRIES = 3;                            // dressings in a row that did not hold, then it is left bare
	inline constexpr auto        SAVE_QUIET = std::chrono::seconds(5);     // nothing dressed this long after a save began, unless it is told done

	// A rack's entry in one order: its items sorted, each once, and mods only for those.
	[[nodiscard]] inline Entry Tidy(Entry a_entry)
	{
		std::ranges::sort(a_entry.items);
		a_entry.items.erase(std::unique(a_entry.items.begin(), a_entry.items.end()), a_entry.items.end());
		std::erase_if(a_entry.mods, [&](const Protocol::ItemMods& a_mods) { return !std::ranges::binary_search(a_entry.items, a_mods.item); });
		std::ranges::stable_sort(a_entry.mods, {}, &Protocol::ItemMods::item);
		a_entry.mods.erase(std::ranges::unique(a_entry.mods, {}, &Protocol::ItemMods::item).begin(), a_entry.mods.end());
		return a_entry;
	}

	// Split into what a packet holds.
	[[nodiscard]] inline std::vector<std::vector<Entry>> Chunks(const std::vector<Entry>& a_entries)
	{
		std::vector<std::vector<Entry>> out;
		for (std::size_t i = 0; i < a_entries.size(); i += Protocol::MAX_RACK_GEAR) {
			const auto end = (std::min)(a_entries.size(), i + Protocol::MAX_RACK_GEAR);
			out.emplace_back(a_entries.begin() + static_cast<std::ptrdiff_t>(i), a_entries.begin() + static_cast<std::ptrdiff_t>(end));
		}
		return out;
	}

	// ---- Our own racks ---------------------------------------------------------------------------------------

	class Reporter
	{
	public:
		void SendAll() { all = true; }

		[[nodiscard]] bool Due(Clock::time_point a_now) const { return a_now >= nextLook; }

		// What to say now. a_racks: our racks as read in this look; one not in it (its cell isn't loaded, its things not read
		// yet) stays as it was said. a_gone(ref): it is no rack of ours any more. A rack never said that is bare is not said:
		// a copy is bare until told otherwise.
		template <class Gone>
		[[nodiscard]] std::vector<Entry> Look(const std::vector<Entry>& a_racks, Gone&& a_gone, Clock::time_point a_now)
		{
			nextLook = a_now + LOOK_EVERY;
			std::erase_if(said, [&](const auto& a_said) { return a_gone(a_said.first); });
			std::vector<std::uint32_t> changed;
			for (const auto& read : a_racks) {
				auto       rack = Tidy(read);
				const auto it = said.find(rack.refId);
				if (it == said.end() ? rack.items.empty() || said.size() >= MAX_RACKS : it->second == rack) {
					continue;
				}
				changed.push_back(rack.refId);
				said.insert_or_assign(rack.refId, std::move(rack));
			}
			const bool everything = all || a_now >= nextAll;
			if (everything) {
				all = false;
				nextAll = a_now + SAY_ALL_EVERY;
			}
			std::vector<Entry> out;
			for (const auto& [ref, rack] : said) {
				if (everything || std::ranges::contains(changed, ref)) {
					out.push_back(rack);
				}
			}
			return out;
		}

		[[nodiscard]] bool        Has(std::uint32_t a_ref) const { return said.contains(a_ref); }
		[[nodiscard]] std::size_t Size() const { return said.size(); }

		void Clear()
		{
			said.clear();
			all = true;
			nextLook = {};
			nextAll = {};
		}

	private:
		std::map<std::uint32_t, Entry> said;
		bool                           all = true;
		Clock::time_point              nextLook{};
		Clock::time_point              nextAll{};
	};

	// ---- Friends' racks, as their games said -----------------------------------------------------------------

	using Key = std::pair<std::uint32_t, std::uint32_t>;  // (player, their reference), as WorkshopSync keys the copies

	enum class Hear
	{
		kKept,
		kOurs,  // about a rack this game built, whoever it is said to be from: never shown on anything
		kFull,
	};

	class Heard
	{
	public:
		// a_us: our own number. a_ourRack: the reference named is a rack this game built. a_copy: we hold a copy of a rack of
		// that player's under that reference (two games can give two racks one number, and then it is theirs).
		Hear Set(std::uint32_t a_us, std::uint32_t a_player, Entry a_entry, bool a_ourRack, bool a_copy)
		{
			if (a_player == 0 || a_player == a_us || (a_ourRack && !a_copy)) {
				return Hear::kOurs;
			}
			const Key  key{ a_player, a_entry.refId };
			const auto it = racks.find(key);
			if (it == racks.end()) {
				const auto from = racks.lower_bound({ a_player, 0 });
				const auto to = racks.upper_bound({ a_player, ~0u });
				if (static_cast<std::size_t>(std::distance(from, to)) >= MAX_RACKS) {
					return Hear::kFull;
				}
			}
			racks.insert_or_assign(key, Tidy(std::move(a_entry)));
			return Hear::kKept;
		}

		// What their rack wears; null: nothing said, or bare.
		[[nodiscard]] const Entry* Of(const Key& a_key) const
		{
			const auto it = racks.find(a_key);
			return it != racks.end() && !it->second.items.empty() ? &it->second : nullptr;
		}

		void Forget(const Key& a_key) { racks.erase(a_key); }
		void ForgetPlayer(std::uint32_t a_player)
		{
			std::erase_if(racks, [&](const auto& a_rack) { return a_rack.first.first == a_player; });
		}
		void                      Clear() { racks.clear(); }
		[[nodiscard]] std::size_t Size() const { return racks.size(); }

	private:
		std::map<Key, Entry> racks;
	};

	// ---- What gets out of a copy -----------------------------------------------------------------------------

	// One thing we put on a copy, with the mods it carries there (sorted).
	struct Given
	{
		std::uint32_t              item = 0;
		std::int32_t               count = 1;
		std::vector<std::uint32_t> mods;

		bool operator==(const Given&) const = default;
	};

	// One stack of that item where it went, by its number.
	struct Stack
	{
		std::uint32_t              count = 0;
		std::vector<std::uint32_t> mods;              // sorted
		bool                       marked = false;    // worn, named, a favorite or a quest's: it was there before
	};

	enum class Take
	{
		kTake,     // stack number stack, count of it
		kNotOurs,  // not a thing we put on that copy, or all of ours is taken back already
		kUnsure,   // no stack, or more than one, can be it: nothing is taken
	};

	struct Taking
	{
		Take          what = Take::kNotOurs;
		std::uint32_t stack = 0;
		std::int32_t  count = 0;

		bool operator==(const Taking&) const = default;
	};

	// The game said a_count of a_item left the copy for someone whose stacks of it are a_stacks now. Taken back: that item, at
	// most what left and at most what we gave, from the one stack with the mods we gave it. The same piece of theirs that was
	// there before keeps its count; where it can't be told apart, nothing is taken.
	[[nodiscard]] inline Taking Judge(const std::vector<Given>& a_given, std::uint32_t a_item, std::int32_t a_count, const std::vector<Stack>& a_stacks)
	{
		const auto given = std::ranges::find(a_given, a_item, &Given::item);
		if (given == a_given.end() || a_count <= 0 || given->count <= 0) {
			return {};
		}
		const auto                 count = (std::min)(a_count, given->count);
		std::optional<std::uint32_t> only;
		for (std::uint32_t i = 0; i < a_stacks.size(); ++i) {
			const auto& stack = a_stacks[i];
			if (stack.marked || stack.mods != given->mods || stack.count < static_cast<std::uint32_t>(count)) {
				continue;
			}
			if (only) {
				return { Take::kUnsure };
			}
			only = i;
		}
		return only ? Taking{ Take::kTake, *only, count } : Taking{ Take::kUnsure };
	}

	// Someone put a_count of a_item into a copy that has a_given of ours on it (a bare one: nothing), and its stacks of it are
	// a_stacks now: the number of the one that goes back to them. Ours is worn, so one with other mods than ours is theirs for
	// certain; else one that is not worn, which is the same thing. None: there is none that isn't ours.
	[[nodiscard]] inline std::optional<std::uint32_t> JudgeReturn(const std::vector<Given>& a_given, std::uint32_t a_item, std::int32_t a_count, const std::vector<Stack>& a_stacks)
	{
		if (a_count <= 0) {
			return std::nullopt;
		}
		const auto ours = std::ranges::find(a_given, a_item, &Given::item);
		for (const bool certain : { true, false }) {
			for (std::uint32_t i = 0; i < a_stacks.size(); ++i) {
				const auto& stack = a_stacks[i];
				const bool  notTheirs = certain ? ours != a_given.end() && stack.mods == ours->mods : stack.marked;
				if (!notTheirs && stack.count >= static_cast<std::uint32_t>(a_count)) {
					return i;
				}
			}
		}
		return std::nullopt;
	}

	// Something that got out of a copy, or into one, as the game said it.
	struct Move
	{
		std::uint32_t copy = 0;
		std::uint32_t other = 0;  // who has it, or put it in; 0: the world
		std::uint32_t item = 0;
		std::int32_t  count = 0;
		std::uint32_t ref = 0;    // the reference made of it, when it lies in the world
		bool          in = false;

		bool operator==(const Move&) const = default;
	};

	// The copies watched, every one that stands, dressed or bare, and what moved at them until it is put right. The caller locks.
	class Moves
	{
	public:
		static constexpr std::size_t MAX = 256;

		void Watch(std::unordered_set<std::uint32_t> a_copies) { copies = std::move(a_copies); }
		void WatchToo(std::uint32_t a_copy) { copies.insert(a_copy); }

		// The game moved a_count of a_item from one inventory to another (0: nowhere, or the world as a_ref). True: at a copy.
		bool Note(std::uint32_t a_from, std::uint32_t a_to, std::uint32_t a_item, std::int32_t a_count, std::uint32_t a_ref)
		{
			const bool out = copies.contains(a_from);
			if (!out && !copies.contains(a_to)) {
				return false;
			}
			const auto other = out ? a_to : a_from;
			if (a_count > 0 && (other != 0 || (out && a_ref != 0)) && moves.size() < MAX) {
				moves.push_back({ .copy = out ? a_from : a_to, .other = other, .item = a_item, .count = a_count, .ref = a_ref, .in = !out });
			}
			return true;
		}

		[[nodiscard]] std::vector<Move> Take() { return std::exchange(moves, {}); }
		[[nodiscard]] std::size_t       Watched() const { return copies.size(); }
		void                            Clear()
		{
			copies.clear();
			moves.clear();
		}

	private:
		std::unordered_set<std::uint32_t> copies;
		std::vector<Move>                 moves;
	};

	// ---- The copies we dressed -------------------------------------------------------------------------------

	// A copy as it is now.
	struct Now
	{
		std::uint32_t handle = 0;
		bool          alive = false;
		bool          shut = false;   // its activation reads as blocked
		bool          ready = false;  // loaded and settled: item work may be done on it
		bool          wears = true;   // it wears all we put on it (read only of one dressed)
	};

	enum class Step
	{
		kNone,
		kDress,   // emptied, then dressed in what its builder's game said
		kEmpty,   // what we put on it out, now
		kRemake,  // it died: taken away, and made again
	};

	class Dressed
	{
	public:
		struct Copy
		{
			Key                    key;
			std::uint32_t          handle = 0;
			std::uint32_t          base = 0;    // its reference's own base
			Entry                  as;          // what it was dressed as
			std::vector<Given>     given;       // what is on it of ours; empty: nothing
			Protocol::WorkshopItem piece;       // the piece as it stands, to make it again
			Clock::time_point      at{};
			int                    tries = 0;
		};

		// a_want: what its builder's game says it wears (null: nothing).
		[[nodiscard]] Step Next(std::uint32_t a_id, const Now& a_now, const Entry* a_want, Clock::time_point a_at) const
		{
			const auto it = copies.find(a_id);
			const bool on = it != copies.end() && !it->second.given.empty();
			if (on && !a_now.alive) {
				return Step::kRemake;
			}
			if (on && (!a_now.shut || !a_want || it->second.handle != a_now.handle)) {
				return Step::kEmpty;
			}
			if (!a_want || !a_now.alive || !a_now.shut || !a_now.ready || a_at < quietUntil) {
				return Step::kNone;
			}
			if (it == copies.end() || it->second.handle != a_now.handle) {
				return Step::kDress;
			}
			if (a_at - it->second.at < DRESS_GAP) {
				return Step::kNone;
			}
			if (it->second.as != *a_want) {
				return Step::kDress;
			}
			return (!on || !a_now.wears) && it->second.tries < MAX_TRIES ? Step::kDress : Step::kNone;
		}

		// It is about to be dressed as a_as. Noted before anything goes on it, so nothing is on a copy that is not in the book.
		Copy& Begin(std::uint32_t a_id, const Key& a_key, std::uint32_t a_handle, std::uint32_t a_base, const Entry& a_as, Clock::time_point a_at)
		{
			auto& copy = copies[a_id];
			copy.tries = copy.handle == a_handle && copy.as == a_as ? copy.tries + 1 : 1;
			copy.key = a_key;
			copy.handle = a_handle;
			copy.base = a_base;
			copy.as = a_as;
			copy.given.clear();
			copy.at = a_at;
			return copy;
		}

		// It is empty again; bare for a save's sake (a_again), it is dressed again as if it were new.
		void Emptied(std::uint32_t a_id, bool a_again = false)
		{
			if (const auto it = copies.find(a_id); it != copies.end()) {
				if (a_again) {
					copies.erase(it);
				} else {
					it->second.given.clear();
				}
			}
		}

		// Some of it was taken back: not ours to take twice.
		void TakenBack(std::uint32_t a_id, std::uint32_t a_item, std::int32_t a_count)
		{
			const auto it = copies.find(a_id);
			if (it == copies.end()) {
				return;
			}
			if (const auto given = std::ranges::find(it->second.given, a_item, &Given::item); given != it->second.given.end()) {
				given->count -= a_count;
			}
		}

		[[nodiscard]] Copy* Find(std::uint32_t a_id)
		{
			const auto it = copies.find(a_id);
			return it != copies.end() ? &it->second : nullptr;
		}
		// What is on it of ours; nothing on a bare one.
		[[nodiscard]] std::vector<Given> GivenOf(std::uint32_t a_id) const
		{
			const auto it = copies.find(a_id);
			return it != copies.end() ? it->second.given : std::vector<Given>{};
		}
		void Forget(std::uint32_t a_id) { copies.erase(a_id); }

		enum class There
		{
			kLoaded,
			kUnloaded,  // its cell went: the game wrote it to the cell's record, with what it wore
			kDeleted,
		};

		// Those that went. One whose cell unloaded while it was dressed: a_drop(id, copy) drops that record, so that no save
		// holds it, and has the piece made again when its cell is back. a_there(id): how it is now.
		template <class ThereFn, class Drop>
		std::size_t Gone(ThereFn&& a_there, Drop&& a_drop)
		{
			std::size_t dropped = 0;
			for (auto it = copies.begin(); it != copies.end();) {
				const auto there = a_there(it->first);
				if (there == There::kLoaded) {
					++it;
					continue;
				}
				const auto id = it->first;
				const auto copy = std::move(it->second);
				it = copies.erase(it);  // before a_drop: should it throw, it isn't done twice
				if (there == There::kUnloaded && !copy.given.empty()) {
					a_drop(id, copy);
					++dropped;
				}
			}
			return dropped;
		}

		struct Saved
		{
			std::size_t emptied = 0;
			std::size_t takenOut = 0;  // one that could not be emptied
			std::size_t dropped = 0;   // one whose cell was not loaded: its record
		};

		// A save comes: no copy goes into it dressed. Each is emptied (a_empty(id): true when nothing of ours is on it any
		// more), else taken out of the world and made again after (a_takeOut); one whose cell is not loaded has its record
		// dropped (Gone). Dressed again once the save is done.
		template <class ThereFn, class Drop, class Empty, class TakeOut>
		Saved BeforeSave(ThereFn&& a_there, Drop&& a_drop, Empty&& a_empty, TakeOut&& a_takeOut, Clock::time_point a_now)
		{
			quietUntil = a_now + SAVE_QUIET;
			Saved saved;
			saved.dropped = Gone(a_there, a_drop);
			for (auto it = copies.begin(); it != copies.end();) {
				if (it->second.given.empty()) {
					++it;
					continue;
				}
				if (a_empty(it->first)) {
					++saved.emptied;
				} else {
					a_takeOut(it->first, it->second);
					++saved.takenOut;
				}
				it = copies.erase(it);
			}
			return saved;
		}

		void SaveDone() { quietUntil = {}; }

		[[nodiscard]] std::size_t Size() const
		{
			return static_cast<std::size_t>(std::ranges::count_if(copies, [](const auto& a_copy) { return !a_copy.second.given.empty(); }));
		}
		template <class F>
		void Each(F&& a_do) const
		{
			for (const auto& [id, copy] : copies) {
				a_do(id, copy);
			}
		}
		void Clear() { copies.clear(); }

	private:
		std::unordered_map<std::uint32_t, Copy> copies;
		Clock::time_point                       quietUntil{};
	};
}
