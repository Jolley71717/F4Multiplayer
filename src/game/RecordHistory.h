#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// What our world held of the items given between players (DropBook::Record's bytes) as each of a character's saves was
// written, kept in a file beside the sessions. F4SE writes a plugin's co-save records only while the plugin is there: one save
// made with the mod switched off, or a co-save lost on the way, says nothing of them, and read as a save from before it all,
// what the player gave would leave the session (their world doesn't have it: lost) and what they took would lie there again
// (they carry it: doubled). Such a save goes on from the world as we last knew it when it was written. One from before anything
// kept here is what it seems, a save from before it all. Free of the game so it can be tested; Drops keeps one.
class RecordHistory
{
public:
	static constexpr std::size_t   MAX_STATES = 32;
	static constexpr std::size_t   MAX_BYTES = 1u << 20;
	static constexpr std::uint32_t MAGIC = 0x52483446;  // "F4HR"
	static constexpr std::uint16_t VERSION = 1;
	// A save's file is written about when its co-save is, a little sooner or later.
	static constexpr std::int64_t NEAR = 60;

	// Our world holds a_bytes at a_time (seconds since 1970): saved, or loaded, then. False: as it already was, nothing new to
	// keep.
	bool Note(std::int64_t a_time, std::span<const std::uint8_t> a_bytes)
	{
		if (a_bytes.size() > MAX_BYTES) {
			return false;
		}
		while (!states.empty() && states.back().time > a_time) {
			states.pop_back();  // the PC's clock was set back: what is said last is what holds
		}
		if (!states.empty() && std::ranges::equal(states.back().bytes, a_bytes)) {
			return false;
		}
		states.push_back({ a_time, { a_bytes.begin(), a_bytes.end() } });
		Trim();
		return true;
	}

	// What our world held as a save written at a_time was; nullptr: nothing was kept yet.
	[[nodiscard]] const std::vector<std::uint8_t>* At(std::int64_t a_time) const
	{
		const std::vector<std::uint8_t>* out = nullptr;
		for (const auto& state : states) {
			if (state.time > a_time + NEAR) {
				break;
			}
			out = &state.bytes;
		}
		return out;
	}

	[[nodiscard]] std::size_t Size() const { return states.size(); }

	[[nodiscard]] std::string Save() const
	{
		std::string out;
		const auto  put = [&](const auto& a_value) { out.append(reinterpret_cast<const char*>(&a_value), sizeof(a_value)); };
		put(MAGIC);
		put(VERSION);
		put(static_cast<std::uint16_t>(states.size()));
		for (const auto& state : states) {
			put(state.time);
			put(static_cast<std::uint32_t>(state.bytes.size()));
			out.append(reinterpret_cast<const char*>(state.bytes.data()), state.bytes.size());
		}
		return out;
	}

	// A file's bytes; nullopt when it can't be read whole (a damaged one tells nothing).
	[[nodiscard]] static std::optional<RecordHistory> Load(std::string_view a_text)
	{
		std::size_t offset = 0;
		const auto  take = [&](auto& a_value) {
			if (a_text.size() - offset < sizeof(a_value)) {
				return false;
			}
			std::memcpy(&a_value, a_text.data() + offset, sizeof(a_value));
			offset += sizeof(a_value);
			return true;
		};
		std::uint32_t magic = 0;
		std::uint16_t version = 0;
		std::uint16_t count = 0;
		if (!take(magic) || magic != MAGIC || !take(version) || version != VERSION || !take(count) || count > MAX_STATES) {
			return std::nullopt;
		}
		RecordHistory out;
		for (std::uint16_t i = 0; i < count; ++i) {
			State         state;
			std::uint32_t size = 0;
			if (!take(state.time) || !take(size) || size > a_text.size() - offset || (!out.states.empty() && state.time < out.states.back().time)) {
				return std::nullopt;
			}
			state.bytes.assign(a_text.begin() + static_cast<std::ptrdiff_t>(offset), a_text.begin() + static_cast<std::ptrdiff_t>(offset + size));
			offset += size;
			out.states.push_back(std::move(state));
		}
		if (offset != a_text.size()) {
			return std::nullopt;
		}
		out.Trim();
		return out;
	}

private:
	struct State
	{
		std::int64_t              time = 0;
		std::vector<std::uint8_t> bytes;
	};

	void Trim()
	{
		std::size_t total = 0;
		for (const auto& state : states) {
			total += state.bytes.size();
		}
		while (states.size() > MAX_STATES || (total > MAX_BYTES && states.size() > 1)) {
			total -= states.front().bytes.size();
			states.pop_front();
		}
	}

	std::deque<State> states;  // the oldest first
};
