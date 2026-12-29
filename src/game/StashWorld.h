#pragma once

#include "Protocol.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

// What our world knows for the one pile of shared storage (PileStash.h) besides its count, kept with the save whatever session it
// plays in. Free of the game so it can be tested; Storage.cpp keeps one.
//
// - Changes of our own stash at a container that isn't in memory (Later). The game has a container of a plugin only while its cell
//   is loaded, and a catch-up, or a share handed back, comes wherever our player is. Such a change counts as made at once and is made
//   when the container is here; one that then finds less than it was to take says so (our world owes it: StorageView::Client::StashShort).
// - Which containers only the session ever changed in our world (Untouched). The engine marks a container whose inventory was changed
//   (the change flag 0x20, set by its AddInventoryItem +502C70 and its removes, kept in the save), by us too.
// - What the session put into our own copy of a container, and nobody took out since (Mirrored). While nobody keeps the container it is
//   ordinary loot, and a put goes into every game's copy: the host's has it too, and it must not go into the pile as ours as well.
// - Which characters our world was played as (Origin). A save made from a friend's holds the same things as theirs, and must put
//   nothing into the pile. The game gives a character its ID as the name is confirmed, so one renamed since has another: every ID
//   our world was seen under counts.
namespace StashWorld
{
	using Key = std::pair<std::uint32_t, std::uint32_t>;  // container, item

	// Makes a change at a container that is here (> 0 a put, < 0 a take); what was made of it.
	using MoveFn = std::function<std::int64_t(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count)>;
	// A take counted as made found this many fewer.
	using ShortFn = std::function<void(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_missing)>;

	class Later
	{
	public:
		// A change of our own stash. a_here: the container is in memory. What counts as made: a put all of it; a take all of it at a
		// container that isn't here, else what there was.
		std::int64_t Change(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count, bool a_here, const MoveFn& a_move, const ShortFn& a_short)
		{
			const Key key{ a_container, a_item };
			if (!a_here) {
				Add(key, a_count);
				return a_count;
			}
			// What waits there goes with it, as one: a take that waited is paid by a put that comes now, never missed first.
			const auto missing = Make(key, Taken(key) + a_count, a_move);
			const auto ours = a_count < 0 ? (std::min)(missing, -a_count) : 0;
			if (missing > ours) {
				a_short(a_container, a_item, missing - ours);
			}
			return a_count + ours;
		}

		// a_here(container): whether it can be changed now. What waits at those is made.
		void Settle(const std::function<bool(std::uint32_t)>& a_here, const MoveFn& a_move, const ShortFn& a_short)
		{
			for (auto it = waiting.begin(); it != waiting.end();) {
				const auto container = it->first.first;
				const Key  last{ container, (std::numeric_limits<std::uint32_t>::max)() };
				const auto end = waiting.upper_bound(last);
				if (!a_here(container)) {
					it = end;
					continue;
				}
				std::vector<std::pair<Key, std::int64_t>> due(it, end);
				it = waiting.erase(it, end);
				for (const auto& [key, count] : due) {
					if (const auto missing = Make(key, count, a_move); missing > 0) {
						a_short(key.first, key.second, missing);
					}
				}
				it = waiting.upper_bound(last);
			}
		}

		[[nodiscard]] bool                                Empty() const { return waiting.empty(); }
		[[nodiscard]] const std::map<Key, std::int64_t>& Waiting() const { return waiting; }
		void                                              Set(std::map<Key, std::int64_t> a_waiting) { waiting = std::move(a_waiting); }

	private:
		void Add(const Key& a_key, std::int64_t a_count)
		{
			if (a_count != 0 && (waiting[a_key] += a_count) == 0) {
				waiting.erase(a_key);
			}
		}

		std::int64_t Taken(const Key& a_key)
		{
			const auto it = waiting.find(a_key);
			return it == waiting.end() ? 0 : waiting.extract(it).mapped();
		}

		// How many a take found missing. What of a put the game wouldn't take waits on.
		std::int64_t Make(const Key& a_key, std::int64_t a_count, const MoveFn& a_move)
		{
			if (a_count == 0) {
				return 0;
			}
			const auto done = a_move(a_key.first, a_key.second, a_count);
			if (a_count < 0) {
				return done - a_count;
			}
			Add(a_key, a_count - done);
			return 0;
		}

		std::map<Key, std::int64_t> waiting;
	};

	class Untouched
	{
	public:
		// The session changes a container now. a_changed: whether the game has it as changed already (unknown counts as changed).
		void SessionChanges(std::uint32_t a_container, bool a_changed)
		{
			if (!a_changed && containers.size() < MAX) {
				containers.insert(a_container);
			}
		}
		// Our player moved something in or out of our own copy.
		void PlayerMoved(std::uint32_t a_container) { containers.erase(a_container); }
		// Whether anybody but the session ever changed what our copy holds.
		[[nodiscard]] bool Used(std::uint32_t a_container, bool a_changed) const { return a_changed && !containers.contains(a_container); }

		[[nodiscard]] const std::set<std::uint32_t>& All() const { return containers; }
		void                                         Set(std::set<std::uint32_t> a_all) { containers = std::move(a_all); }

		static constexpr std::size_t MAX = 65536;

	private:
		std::set<std::uint32_t> containers;
	};

	// What the session put into our copies of storage while nobody kept them, by container and item. Whoever put it, the host's copy got it
	// too, and still has it, but for what of our own its first claim took back out (Protocol::PileKind::kUnput): only that is ours alone.
	// The rest stays in our own copy, out of the pile; it is never taken away, so a count that is too high hides something of ours and
	// loses nothing.
	//
	// It also says how many a friend's take may have from our copy (Now): what the session we are in put there and nobody took since. All
	// games count that alike, a take using it first whoever makes it, so their copies agree; and with the save, so a load doesn't end it.
	// What another session put is not in it: a friend of this one may never have had it, and their take is of their own things.
	class Mirrored
	{
	public:
		struct Count
		{
			std::int64_t there = 0;  // in our copy, from the session
			std::int64_t ours = 0;   // our player's own puts in this session, less their takes: no more of it can be ours alone
			std::int64_t now = 0;    // of what is there, from this session

			bool operator==(const Count&) const = default;
		};

		// Our world plays in a_session from here.
		void Play(std::uint64_t a_session)
		{
			if (std::exchange(session, a_session) == a_session) {
				return;
			}
			for (auto it = counts.begin(); it != counts.end();) {
				it->second = { .there = it->second.there };
				it = it->second.there == 0 ? counts.erase(it) : std::next(it);
			}
		}

		// A move of ours (a_ours) or another player's (> 0 a put, < 0 a take) went into our copy. A take uses what the session put there
		// first, as it does in every other game's copy.
		void Moved(const Key& a_key, std::int64_t a_count, bool a_ours)
		{
			if (a_count == 0 || (a_count < 0 && !counts.contains(a_key)) || (a_count > 0 && counts.size() >= MAX && !counts.contains(a_key))) {
				return;
			}
			auto& count = counts[a_key];
			count.there = Added(count.there, a_count);
			count.now = Added(count.now, a_count);
			if (a_ours) {
				count.ours = Added(count.ours, a_count);
			}
			Tidy(a_key);
		}

		// The host's copy gave a_count of what a friend had put there back out. Ours (a_ours): it is ours alone, as far as our world has it.
		void Unput(const Key& a_key, std::int64_t a_count, bool a_ours)
		{
			const auto it = counts.find(a_key);
			if (it == counts.end()) {
				return;
			}
			if (a_ours) {
				const auto alone = (std::max)(std::int64_t{ 0 }, (std::min)({ a_count, it->second.there, it->second.ours }));
				it->second.there -= alone;
				it->second.ours -= alone;
			}
			it->second.now = Added(it->second.now, -a_count);
			Tidy(a_key);
		}

		// The session's log has a_count of it in our copy (Protocol::kStorageEarlier): no fewer than that, whatever our world counted
		// (one from before 0.44.0 counted nothing). Too many only leaves something of ours out of the pile.
		void AtLeast(const Key& a_key, std::int64_t a_count)
		{
			if (a_count <= 0 || (counts.size() >= MAX && !counts.contains(a_key))) {
				return;
			}
			auto& there = counts[a_key].there;
			there = (std::max)(there, (std::min<std::int64_t>)(a_count, Protocol::MAX_PILE_COUNT));
		}

		[[nodiscard]] std::int64_t Of(const Key& a_key) const
		{
			const auto it = counts.find(a_key);
			return it != counts.end() ? it->second.there : 0;
		}

		[[nodiscard]] std::int64_t Now(const Key& a_key) const
		{
			const auto it = counts.find(a_key);
			return it != counts.end() ? it->second.now : 0;
		}

		[[nodiscard]] const std::map<Key, Count>& All() const { return counts; }
		[[nodiscard]] std::uint64_t               Session() const { return session; }
		void                                      Set(std::map<Key, Count> a_all, std::uint64_t a_session)
		{
			counts = std::move(a_all);
			session = a_session;
		}

		static constexpr std::size_t MAX = 65536;

	private:
		static std::int64_t Added(std::int64_t a_to, std::int64_t a_count) { return std::clamp<std::int64_t>(a_to + a_count, 0, Protocol::MAX_PILE_COUNT); }

		void Tidy(const Key& a_key)
		{
			if (const auto it = counts.find(a_key); it != counts.end() && it->second == Count{}) {
				counts.erase(it);
			}
		}

		std::map<Key, Count> counts;
		std::uint64_t        session = 0;  // the one `now` and `ours` are of
	};

	// The world is played as a_character now (CharacterBinding::Character; 0 names nobody: every character made by console has it).
	inline void PlayedAs(std::vector<std::uint32_t>& a_characters, std::uint32_t a_character)
	{
		if (a_character == 0 || std::ranges::contains(a_characters, a_character)) {
			return;
		}
		if (a_characters.size() >= Protocol::MAX_ORIGIN_CHARACTERS) {
			a_characters.erase(a_characters.begin() + 1);  // the first, whose save it began as, stays
		}
		a_characters.push_back(a_character);
	}

	// Whether two worlds may be made from the same save. Not known counts as true: then nothing goes into the pile. The key is in every
	// save since 0.10.0 and goes with a copy whatever its character is called after. Not seen: a copy of a save that never had the mod's
	// co-save, renamed before its first play with one.
	[[nodiscard]] inline bool Related(const Protocol::WorldOrigin& a_ours, const std::optional<Protocol::WorldOrigin>& a_theirs)
	{
		if (!a_theirs || a_ours.key == 0 || a_theirs->key == 0 || a_ours.key == a_theirs->key || a_ours.characters.empty() || a_theirs->characters.empty()) {
			return true;
		}
		return std::ranges::any_of(a_ours.characters, [&](std::uint32_t a_id) { return std::ranges::contains(a_theirs->characters, a_id); });
	}

	// ---- the co-save's record: the characters, the untouched containers, what waits (container, item, 8 bytes of count), and from
	// version 2 what the session put into our copies (container, item, and 8 bytes for each of Mirrored::Count), each list after its
	// length, and last the session those counts are of (8 bytes).

	inline constexpr std::uint32_t VERSION_1 = 1;
	inline constexpr std::uint32_t VERSION = 2;
	inline constexpr std::size_t   MAX_WAITING = 262144;  // far more than a session's log can make
	inline constexpr std::size_t   MAX_LENGTH = 24 + 4 * Protocol::MAX_ORIGIN_CHARACTERS + 4 * Untouched::MAX + 16 * MAX_WAITING + 32 * Mirrored::MAX;

	struct Record
	{
		std::vector<std::uint32_t>     characters;
		std::set<std::uint32_t>        untouched;
		std::map<Key, std::int64_t>    waiting;
		std::map<Key, Mirrored::Count> mirrored = {};
		std::uint64_t                  mirroredSession = 0;

		[[nodiscard]] bool Empty() const { return characters.empty() && untouched.empty() && waiting.empty() && mirrored.empty(); }
		bool operator==(const Record&) const = default;
	};

	[[nodiscard]] inline std::vector<std::uint8_t> Encode(const Record& a_record)
	{
		std::vector<std::uint8_t> out;
		const auto put = [&](auto a_value) {
			const auto at = out.size();
			out.resize(at + sizeof(a_value));
			std::memcpy(out.data() + at, &a_value, sizeof(a_value));
		};
		put(static_cast<std::uint32_t>(a_record.characters.size()));
		std::ranges::for_each(a_record.characters, put);
		put(static_cast<std::uint32_t>(a_record.untouched.size()));
		std::ranges::for_each(a_record.untouched, put);
		put(static_cast<std::uint32_t>(a_record.waiting.size()));
		for (const auto& [key, count] : a_record.waiting) {
			put(key.first);
			put(key.second);
			put(count);
		}
		put(static_cast<std::uint32_t>(a_record.mirrored.size()));
		for (const auto& [key, count] : a_record.mirrored) {
			put(key.first);
			put(key.second);
			put(count.there);
			put(count.ours);
			put(count.now);
		}
		put(a_record.mirroredSession);
		return out;
	}

	// a_resolve: the ID a form has in this load order, none when its plugin is gone (then so is the container, or the item).
	[[nodiscard]] inline std::optional<Record> Decode(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve, std::uint32_t a_version = VERSION)
	{
		if (a_version < VERSION_1 || a_version > VERSION) {
			return std::nullopt;
		}
		const auto get = [&](auto& a_value) {
			if (a_bytes.size() < sizeof(a_value)) {
				return false;
			}
			std::memcpy(&a_value, a_bytes.data(), sizeof(a_value));
			a_bytes = a_bytes.subspan(sizeof(a_value));
			return true;
		};
		Record        record;
		std::uint32_t count = 0;
		const auto counted = [&](std::size_t a_most, std::size_t a_size) { return get(count) && count <= a_most && a_bytes.size() >= count * a_size; };
		if (!counted(Protocol::MAX_ORIGIN_CHARACTERS, 4)) {
			return std::nullopt;
		}
		for (auto i = count; i > 0; --i) {
			std::uint32_t id = 0;
			get(id);
			PlayedAs(record.characters, id);
		}
		if (!counted(Untouched::MAX, 4)) {
			return std::nullopt;
		}
		for (auto i = count; i > 0; --i) {
			std::uint32_t id = 0;
			get(id);
			if (const auto container = a_resolve(id); container && *container != 0) {
				record.untouched.insert(*container);
			}
		}
		if (!counted(MAX_WAITING, 16)) {
			return std::nullopt;
		}
		for (auto i = count; i > 0; --i) {
			Key          key;
			std::int64_t n = 0;
			get(key.first);
			get(key.second);
			get(n);
			if (n == 0 || !Protocol::IsPileSum(n)) {
				return std::nullopt;
			}
			const auto container = a_resolve(key.first);
			const auto item = a_resolve(key.second);
			if (container && *container != 0 && item && *item != 0) {
				record.waiting[{ *container, *item }] += n;
			}
		}
		if (a_version > VERSION_1) {
			if (!counted(Mirrored::MAX, 32)) {
				return std::nullopt;
			}
			for (auto i = count; i > 0; --i) {
				Key             key;
				Mirrored::Count of;
				get(key.first);
				get(key.second);
				get(of.there);
				get(of.ours);
				get(of.now);
				if (std::ranges::any_of(std::array{ of.there, of.ours, of.now }, [](std::int64_t a_n) { return a_n < 0 || a_n > Protocol::MAX_PILE_COUNT; }) || of == Mirrored::Count{}) {
					return std::nullopt;
				}
				const auto container = a_resolve(key.first);
				const auto item = a_resolve(key.second);
				if (container && *container != 0 && item && *item != 0) {
					record.mirrored[{ *container, *item }] = of;
				}
			}
			if (!get(record.mirroredSession)) {
				return std::nullopt;
			}
		}
		return a_bytes.empty() ? std::optional{ std::move(record) } : std::nullopt;
	}
}
