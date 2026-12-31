#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// What each of a character's saves says of the items shared between players (some of our co-save records, as they were
// written), kept in a file beside the sessions. F4SE writes a plugin's records only while the plugin is there: a save made with
// the mod switched off, or one whose .f4se file is lost, says nothing, though its world is the one the save before it left. Read
// as a world that never shared anything, what its player gave would leave the session (lost), what they took would lie there
// again (doubled), and every change to a container would be made in it a second time. Such a save has the records its world had
// last. Free of the game so it can be tested; SaveHistory keeps one.
class RecordHistory
{
public:
	static constexpr std::size_t   MAX_STATES = 256;
	static constexpr std::size_t   MAX_BYTES = 4u << 20;  // of them all; one alone may be larger
	static constexpr std::uint32_t MAGIC = 0x52483446;  // "F4HR"
	static constexpr std::uint16_t VERSION = 2;
	// Seconds between a save's file and the moment its records were written, either way.
	static constexpr std::int64_t NEAR_BY = 10;

	struct Record
	{
		std::uint32_t             type = 0;
		std::uint32_t             version = 0;
		std::vector<std::uint8_t> bytes;

		bool operator==(const Record&) const = default;
	};

	// One of the game's own counts of a player (places found, kills, chests looted...), by its name hashed (Who). They only go up.
	struct Count
	{
		std::uint64_t stat = 0;
		std::int64_t  value = 0;

		bool operator==(const Count&) const = default;
	};

	struct State
	{
		std::int64_t             time = 0;  // when the save was written, seconds since 1970
		std::uint64_t            who = 0;   // the player's name, hashed: a new game has the last character's ID until it is named
		double                   days = 0;  // the game's days passed in it
		std::vector<Count>       counts;    // by stat, sorted
		std::vector<std::string> plugins;   // the load order the records' form IDs are of
		std::vector<Record>      records;

		[[nodiscard]] bool SaysTheSame(const State& a_other) const { return who == a_other.who && plugins == a_other.plugins && records == a_other.records; }
	};

	[[nodiscard]] static constexpr std::uint64_t Who(std::string_view a_name)
	{
		std::uint64_t hash = 14695981039346656037ull;
		for (const char c : a_name) {
			hash = (hash ^ static_cast<std::uint8_t>(c)) * 1099511628211ull;
		}
		return hash;
	}

	// Whether a world with a_early's counts can have become one with a_late's: none of them is higher. One that a_late lacks
	// says nothing (a mod's own).
	[[nodiscard]] static bool CanBecome(const std::vector<Count>& a_early, const std::vector<Count>& a_late)
	{
		return std::ranges::all_of(a_early, [&](const Count& a_count) {
			const auto at = std::ranges::lower_bound(a_late, a_count.stat, {}, &Count::stat);
			return at == a_late.end() || at->stat != a_count.stat || a_count.value <= at->value;
		});
	}

	// A save, made now or loaded: put in at its time. False: it is there already. One that says the same as the one before it is
	// kept too: an older save put in between them later would else speak for it.
	bool Note(State a_state)
	{
		if (std::ranges::any_of(states, [&](const State& a_there) {
				return a_there.time >= a_state.time - NEAR_BY && a_there.time <= a_state.time + NEAR_BY && a_there.days == a_state.days &&
				       a_there.counts == a_state.counts && a_there.SaysTheSame(a_state);
			})) {
			return false;
		}
		states.insert(std::ranges::upper_bound(states, a_state.time, {}, &State::time), std::move(a_state));
		Trim();
		return true;
	}

	struct Past
	{
		const State* state = nullptr;  // nullptr: none is known
		bool         sure = true;      // no other save that could be its past as well says something else and stands on another way
	};

	// What the world of a save without records, written at a_time, had last: of the saves before it that are a_who's and can have
	// become this one (no more days and none of the game's counts higher), the one furthest on. Not simply the last one written:
	// an older save looked at in between is saved again by the game itself, and its world is not this one's past.
	[[nodiscard]] Past For(std::int64_t a_time, std::uint64_t a_who, double a_days, const std::vector<Count>& a_counts) const
	{
		const auto may = [&](const State& a_state) {
			return a_state.time <= a_time + NEAR_BY && a_state.who == a_who && a_state.days <= a_days && CanBecome(a_state.counts, a_counts);
		};
		Past out;
		for (const auto& state : states) {
			if (may(state) && (!out.state || state.days >= out.state->days)) {
				out.state = &state;
			}
		}
		for (const auto& state : states) {
			if (out.state && may(state) && !state.SaysTheSame(*out.state) && !CanBecome(state.counts, out.state->counts)) {
				out.sure = false;
			}
		}
		return out;
	}

	[[nodiscard]] std::size_t Size() const { return states.size(); }

	[[nodiscard]] std::string Save() const
	{
		std::string out;
		const auto  put = [&](const auto& a_value) { out.append(reinterpret_cast<const char*>(&a_value), sizeof(a_value)); };
		const auto  putBytes = [&](const auto& a_bytes) {
			put(static_cast<std::uint32_t>(a_bytes.size()));
			out.append(reinterpret_cast<const char*>(a_bytes.data()), a_bytes.size());
		};
		put(MAGIC);
		put(VERSION);
		put(static_cast<std::uint16_t>(states.size()));
		for (const auto& state : states) {
			put(state.time);
			put(state.who);
			put(state.days);
			put(static_cast<std::uint32_t>(state.counts.size()));
			for (const auto& count : state.counts) {
				put(count.stat);
				put(count.value);
			}
			put(static_cast<std::uint32_t>(state.plugins.size()));
			for (const auto& plugin : state.plugins) {
				putBytes(plugin);
			}
			put(static_cast<std::uint32_t>(state.records.size()));
			for (const auto& record : state.records) {
				put(record.type);
				put(record.version);
				putBytes(record.bytes);
			}
		}
		return out;
	}

	// A file's bytes; nullopt when they can't be read whole (a damaged file tells nothing).
	[[nodiscard]] static std::optional<RecordHistory> Load(std::string_view a_text)
	{
		const auto take = [&](auto& a_value) {
			if (a_text.size() < sizeof(a_value)) {
				return false;
			}
			std::memcpy(&a_value, a_text.data(), sizeof(a_value));
			a_text.remove_prefix(sizeof(a_value));
			return true;
		};
		const auto takeBytes = [&](auto& a_bytes) {
			std::uint32_t size = 0;
			if (!take(size) || size > a_text.size()) {
				return false;
			}
			a_bytes.assign(a_text.begin(), a_text.begin() + static_cast<std::ptrdiff_t>(size));
			a_text.remove_prefix(size);
			return true;
		};
		// A count of entries of at least a_least bytes each: one the rest of the file can hold.
		const auto takeCount = [&](std::uint32_t& a_count, std::size_t a_least) { return take(a_count) && a_count <= a_text.size() / a_least; };

		std::uint32_t magic = 0;
		std::uint16_t version = 0;
		std::uint16_t count = 0;
		if (!take(magic) || magic != MAGIC || !take(version) || version != VERSION || !take(count) || count > MAX_STATES) {
			return std::nullopt;
		}
		RecordHistory out;
		for (std::uint16_t i = 0; i < count; ++i) {
			State         state;
			std::uint32_t entries = 0;
			if (!take(state.time) || !take(state.who) || !take(state.days) || (!out.states.empty() && state.time < out.states.back().time) || !takeCount(entries, 16)) {
				return std::nullopt;
			}
			state.counts.resize(entries);
			if (!std::ranges::all_of(state.counts, [&](Count& a_count) { return take(a_count.stat) && take(a_count.value); }) || !std::ranges::is_sorted(state.counts, {}, &Count::stat) || !takeCount(entries, 4)) {
				return std::nullopt;
			}
			state.plugins.resize(entries);
			if (!std::ranges::all_of(state.plugins, takeBytes) || !takeCount(entries, 12)) {
				return std::nullopt;
			}
			state.records.resize(entries);
			if (!std::ranges::all_of(state.records, [&](Record& a_record) { return take(a_record.type) && take(a_record.version) && takeBytes(a_record.bytes); })) {
				return std::nullopt;
			}
			out.states.push_back(std::move(state));
		}
		return a_text.empty() ? std::optional{ std::move(out) } : std::nullopt;
	}

private:
	// The oldest go first.
	void Trim()
	{
		std::size_t total = 0;
		for (const auto& state : states) {
			total += Length(state);
		}
		while (states.size() > MAX_STATES || (total > MAX_BYTES && states.size() > 1)) {
			total -= Length(states.front());
			states.pop_front();
		}
	}

	[[nodiscard]] static std::size_t Length(const State& a_state)
	{
		std::size_t out = a_state.counts.size() * sizeof(Count);
		for (const auto& plugin : a_state.plugins) {
			out += plugin.size() + 4;
		}
		for (const auto& record : a_state.records) {
			out += record.bytes.size() + 12;
		}
		return out;
	}

	std::deque<State> states;  // by time, the oldest first
};
