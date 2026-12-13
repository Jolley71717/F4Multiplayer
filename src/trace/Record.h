#pragma once

#include "trace/Probes.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// What the engine trace keeps of each probe's calls (docs/ENGINE-TRACE.md), free of the game so it can be tested.
//
// Record runs inside the engine's functions, on whichever thread called them (the main thread, the job threads,
// Havok's), many thousands of times a second: it takes no lock and allocates nothing. Its counters are relaxed atomics;
// the ring is a fixed array each call takes the next slot of with one fetch_add and fills seqlock-style (the slot's
// sequence cleared, the fields written, the sequence set), so a reader on the main thread skips a slot a writer is
// still in. The ring keeps the newest rows: an older one is written over once it has gone round (`dropped` says how
// many). Everything else (the filter's player list, the dump, the order check) runs on the main thread.
namespace Trace
{
	inline constexpr std::uint32_t NO_FRAME = 0xFFFFFFFF;
	inline constexpr std::size_t   THREAD_SLOTS = 8;   // distinct threads named per probe; more is said as "+"
	inline constexpr std::size_t   PLAYER_SLOTS = 16;  // the `players` filter's form IDs
	inline constexpr std::size_t   RING_SIZE = std::size_t{ 1 } << 16;  // rows, a power of two (2 MB)

	// A probe's figures as read at one moment.
	struct Stats
	{
		std::uint64_t calls = 0;
		std::uint64_t main = 0;
		std::uint64_t other = 0;     // any thread but the main one: the game's job threads, Havok's, the audio's
		std::uint64_t filtered = 0;  // calls for an actor the `only` filter left out
		std::uint32_t first = NO_FRAME;
		std::uint32_t last = NO_FRAME;
		std::size_t   threads = 0;
		bool          moreThreads = false;
	};

	// One row of the ring, as read back.
	struct Row
	{
		std::uint64_t seq = 0;
		std::uint32_t frame = 0;
		std::uint32_t thread = 0;
		std::uint32_t tag = 0;
		std::uint32_t extra = 0;
		std::uint16_t probe = 0;
		bool          main = false;
	};

	// Which actors' calls are kept: everyone's, one actor's, or the players' (ours and the stand-ins'). Probes whose tag
	// is not an actor (a quest, a job list) are never filtered.
	class Filter
	{
	public:
		void All()
		{
			players.store(false, std::memory_order_relaxed);
			only.store(0, std::memory_order_relaxed);
		}

		void Only(std::uint32_t a_formId)
		{
			players.store(false, std::memory_order_relaxed);
			only.store(a_formId, std::memory_order_relaxed);
		}

		void Players()
		{
			only.store(0, std::memory_order_relaxed);
			players.store(true, std::memory_order_relaxed);
		}

		[[nodiscard]] bool PlayersOn() const { return players.load(std::memory_order_relaxed); }

		// The players' form IDs, refreshed by the main thread while `players` is on (beyond PLAYER_SLOTS: left out).
		void SetPlayers(std::span<const std::uint32_t> a_ids)
		{
			for (std::size_t i = 0; i < PLAYER_SLOTS; ++i) {
				set[i].store(i < a_ids.size() ? a_ids[i] : 0, std::memory_order_relaxed);
			}
		}

		[[nodiscard]] bool Passes(std::uint32_t a_formId) const
		{
			if (players.load(std::memory_order_relaxed)) {
				if (a_formId == 0) {
					return false;
				}
				for (const auto& id : set) {
					if (id.load(std::memory_order_relaxed) == a_formId) {
						return true;
					}
				}
				return false;
			}
			const auto one = only.load(std::memory_order_relaxed);
			return one == 0 || one == a_formId;
		}

		[[nodiscard]] std::string Describe() const
		{
			if (players.load(std::memory_order_relaxed)) {
				return "players";
			}
			const auto one = only.load(std::memory_order_relaxed);
			return one == 0 ? std::string{ "all" } : std::format("{:08X}", one);
		}

	private:
		std::atomic<bool>                                   players{ false };
		std::atomic<std::uint32_t>                          only{ 0 };
		std::array<std::atomic<std::uint32_t>, PLAYER_SLOTS> set{};
	};

	class Ring
	{
	public:
		explicit Ring(std::size_t a_size = RING_SIZE) :
			slots(std::make_unique<Slot[]>(a_size)),
			mask(a_size - 1)
		{}

		[[nodiscard]] std::size_t Capacity() const { return mask + 1; }
		[[nodiscard]] std::uint64_t Written() const { return head.load(std::memory_order_relaxed); }

		void Push(std::uint16_t a_probe, std::uint32_t a_frame, std::uint32_t a_thread, bool a_main, std::uint32_t a_tag, std::uint32_t a_extra)
		{
			const auto n = head.fetch_add(1, std::memory_order_relaxed);
			auto&      s = slots[n & mask];
			s.seq.store(0, std::memory_order_relaxed);
			std::atomic_thread_fence(std::memory_order_release);
			s.frame.store(a_frame, std::memory_order_relaxed);
			s.thread.store(a_thread, std::memory_order_relaxed);
			s.tag.store(a_tag, std::memory_order_relaxed);
			s.extra.store(a_extra, std::memory_order_relaxed);
			s.probe.store(static_cast<std::uint32_t>(a_probe) | (a_main ? 0x10000u : 0u), std::memory_order_relaxed);
			s.seq.store(n + 1, std::memory_order_release);
		}

		// The rows still held, oldest first; a slot being written, or written over since, is left out.
		[[nodiscard]] std::vector<Row> Read() const
		{
			const auto       end = head.load(std::memory_order_acquire);
			const auto       begin = end > Capacity() ? end - Capacity() : 0;
			std::vector<Row> out;
			out.reserve(static_cast<std::size_t>(end - begin));
			for (auto n = begin; n < end; ++n) {
				const auto& s = slots[n & mask];
				const auto  seq = s.seq.load(std::memory_order_acquire);
				if (seq != n + 1) {
					continue;
				}
				Row row{ .seq = n, .frame = s.frame.load(std::memory_order_relaxed), .thread = s.thread.load(std::memory_order_relaxed),
					.tag = s.tag.load(std::memory_order_relaxed), .extra = s.extra.load(std::memory_order_relaxed) };
				const auto probe = s.probe.load(std::memory_order_relaxed);
				std::atomic_thread_fence(std::memory_order_acquire);
				if (s.seq.load(std::memory_order_relaxed) != seq) {
					continue;
				}
				row.probe = static_cast<std::uint16_t>(probe & 0xFFFF);
				row.main = (probe & 0x10000) != 0;
				out.push_back(row);
			}
			return out;
		}

		// Rows written over before anyone read them.
		[[nodiscard]] std::uint64_t Dropped() const
		{
			const auto n = head.load(std::memory_order_relaxed);
			return n > Capacity() ? n - Capacity() : 0;
		}

		void Clear()
		{
			for (std::size_t i = 0; i <= mask; ++i) {
				slots[i].seq.store(0, std::memory_order_relaxed);
			}
			head.store(0, std::memory_order_release);
		}

	private:
		struct Slot
		{
			std::atomic<std::uint64_t> seq{ 0 };  // its row's number + 1, or 0 while it is written
			std::atomic<std::uint32_t> frame{ 0 };
			std::atomic<std::uint32_t> thread{ 0 };
			std::atomic<std::uint32_t> tag{ 0 };
			std::atomic<std::uint32_t> extra{ 0 };
			std::atomic<std::uint32_t> probe{ 0 };  // the probe, and 0x10000 for the main thread
		};

		std::unique_ptr<Slot[]>    slots;
		std::size_t                mask;
		std::atomic<std::uint64_t> head{ 0 };
	};

	class Recorder
	{
	public:
		// Read by every stub before anything else (Stub.h: cmp byte [on], 0), so it must be one plain byte.
		std::atomic<std::uint8_t> on{ 0 };
		static_assert(sizeof(std::atomic<std::uint8_t>) == 1 && std::atomic<std::uint8_t>::is_always_lock_free);

		Filter filter;

		Recorder()
		{
			for (std::size_t i = 0; i < Probes::COUNT; ++i) {
				ordered[i].store(Probes::PROBES[i].ordered, std::memory_order_relaxed);
			}
		}

		// The ring, made the first time tracing is turned on (2 MB a plugin that never traces doesn't hold). Main thread,
		// before any probe can record.
		void MakeRing(std::size_t a_size = RING_SIZE)
		{
			if (!ring) {
				ringOwner = std::make_unique<Ring>(a_size);
				ring.store(ringOwner.get(), std::memory_order_release);
			}
		}

		void Select(std::size_t a_probe, bool a_on) { selected[a_probe].store(a_on, std::memory_order_relaxed); }
		[[nodiscard]] bool Selected(std::size_t a_probe) const { return selected[a_probe].load(std::memory_order_relaxed); }
		void Order(std::size_t a_probe, bool a_on) { ordered[a_probe].store(a_on, std::memory_order_relaxed); }
		[[nodiscard]] bool Ordered(std::size_t a_probe) const { return ordered[a_probe].load(std::memory_order_relaxed); }

		// One call of a probe. Any thread; no lock, no allocation.
		void Record(std::size_t a_probe, std::uint32_t a_frame, std::uint32_t a_thread, bool a_main, std::uint32_t a_tag, std::uint32_t a_extra)
		{
			if (a_probe >= Probes::COUNT || on.load(std::memory_order_relaxed) == 0 || !selected[a_probe].load(std::memory_order_relaxed)) {
				return;
			}
			auto& c = counters[a_probe];
			if (Probes::PROBES[a_probe].actor && !filter.Passes(a_tag)) {
				c.filtered.fetch_add(1, std::memory_order_relaxed);
				return;
			}
			c.calls.fetch_add(1, std::memory_order_relaxed);
			(a_main ? c.main : c.other).fetch_add(1, std::memory_order_relaxed);
			auto first = c.first.load(std::memory_order_relaxed);
			if (first == NO_FRAME) {
				c.first.compare_exchange_strong(first, a_frame, std::memory_order_relaxed);
			}
			c.last.store(a_frame, std::memory_order_relaxed);
			NoteThread(c, a_thread);
			if (ordered[a_probe].load(std::memory_order_relaxed)) {
				if (const auto r = ring.load(std::memory_order_acquire)) {
					r->Push(static_cast<std::uint16_t>(a_probe), a_frame, a_thread, a_main, a_tag, a_extra);
				}
			}
		}

		[[nodiscard]] Stats Read(std::size_t a_probe) const
		{
			const auto& c = counters[a_probe];
			Stats       s{ .calls = c.calls.load(std::memory_order_relaxed), .main = c.main.load(std::memory_order_relaxed), .other = c.other.load(std::memory_order_relaxed),
				      .filtered = c.filtered.load(std::memory_order_relaxed), .first = c.first.load(std::memory_order_relaxed), .last = c.last.load(std::memory_order_relaxed) };
			for (const auto& t : c.threads) {
				s.threads += t.load(std::memory_order_relaxed) != 0;
			}
			s.moreThreads = c.moreThreads.load(std::memory_order_relaxed);
			return s;
		}

		[[nodiscard]] std::vector<Row> Rows() const
		{
			const auto r = ring.load(std::memory_order_acquire);
			return r ? r->Read() : std::vector<Row>{};
		}

		[[nodiscard]] const Ring* GetRing() const { return ring.load(std::memory_order_acquire); }

		// Every count and row gone (a probe's call that races the clear may keep a part of itself).
		void Clear()
		{
			for (auto& c : counters) {
				c.calls.store(0, std::memory_order_relaxed);
				c.main.store(0, std::memory_order_relaxed);
				c.other.store(0, std::memory_order_relaxed);
				c.filtered.store(0, std::memory_order_relaxed);
				c.first.store(NO_FRAME, std::memory_order_relaxed);
				c.last.store(NO_FRAME, std::memory_order_relaxed);
				for (auto& t : c.threads) {
					t.store(0, std::memory_order_relaxed);
				}
				c.moreThreads.store(false, std::memory_order_relaxed);
			}
			if (const auto r = ring.load(std::memory_order_acquire)) {
				r->Clear();
			}
		}

	private:
		struct Counters
		{
			std::atomic<std::uint64_t>                          calls{ 0 };
			std::atomic<std::uint64_t>                          main{ 0 };
			std::atomic<std::uint64_t>                          other{ 0 };
			std::atomic<std::uint64_t>                          filtered{ 0 };
			std::atomic<std::uint32_t>                          first{ NO_FRAME };
			std::atomic<std::uint32_t>                          last{ NO_FRAME };
			std::array<std::atomic<std::uint32_t>, THREAD_SLOTS> threads{};
			std::atomic<bool>                                   moreThreads{ false };
		};

		// The thread's id in the first free slot, once (a thread id is never 0 on Windows).
		static void NoteThread(Counters& a_c, std::uint32_t a_thread)
		{
			for (auto& slot : a_c.threads) {
				auto seen = slot.load(std::memory_order_relaxed);
				if (seen == a_thread) {
					return;
				}
				if (seen == 0) {
					if (slot.compare_exchange_strong(seen, a_thread, std::memory_order_relaxed) || seen == a_thread) {
						return;
					}
				}
			}
			a_c.moreThreads.store(true, std::memory_order_relaxed);
		}

		std::array<Counters, Probes::COUNT>          counters{};
		std::array<std::atomic<bool>, Probes::COUNT> selected{};
		std::array<std::atomic<bool>, Probes::COUNT> ordered{};
		std::atomic<Ring*>                                      ring{ nullptr };
		std::unique_ptr<Ring>                                   ringOwner;
	};

	// --- the dump ---

	// A probe's line in the log: `EngineTrace: <name> calls=.. main=.. other=.. threads=.. frames=a-b filtered=.. ring=..`.
	// a_state is "on" for a probe being recorded, or why not ("off", "refused: ...").
	inline std::string Line(std::string_view a_name, std::string_view a_state, const Stats& a_stats, std::size_t a_ringRows)
	{
		const auto frames = a_stats.first == NO_FRAME ? std::string{ "none" } : std::format("{}-{}", a_stats.first, a_stats.last);
		return std::format("EngineTrace: {} {} calls={} main={} other={} threads={}{} frames={} filtered={} ring={}", a_name, a_state, a_stats.calls, a_stats.main, a_stats.other,
			a_stats.threads, a_stats.moreThreads ? "+" : "", frames, a_stats.filtered, a_ringRows);
	}

	inline constexpr std::string_view CSV_HEADER = "seq,frame,probe,thread,main,tag,extra";

	inline std::string CsvRow(const Row& a_row)
	{
		const auto name = a_row.probe < Probes::COUNT ? Probes::PROBES[a_row.probe].name : std::string_view{ "?" };
		return std::format("{},{},{},{},{},{:08X},{}", a_row.seq, a_row.frame, name, a_row.thread, a_row.main ? 1 : 0, a_row.tag, a_row.extra);
	}

	// How many rows of each probe a ring read holds.
	inline std::array<std::size_t, Probes::COUNT> RowsByProbe(std::span<const Row> a_rows)
	{
		std::array<std::size_t, Probes::COUNT> out{};
		for (const auto& row : a_rows) {
			if (row.probe < out.size()) {
				++out[row.probe];
			}
		}
		return out;
	}

	// --- "A ran before B" ---

	// Over the ring's rows: each frame (with a_sameTag, each frame and tag: one actor's) where both probes ran, whether
	// a's first call came before b's first call.
	struct Ordering
	{
		std::uint32_t                groups = 0;  // frames (or frame and tag) with both
		std::uint32_t                held = 0;    // a first
		std::uint32_t                broke = 0;   // b first
		std::uint32_t                onlyA = 0;
		std::uint32_t                onlyB = 0;
		std::optional<std::uint32_t> firstBroke;  // the first frame where b came first
	};

	inline Ordering Order(std::span<const Row> a_rows, std::uint16_t a_a, std::uint16_t a_b, bool a_sameTag)
	{
		struct Firsts
		{
			std::optional<std::uint64_t> a, b;
		};
		std::map<std::pair<std::uint32_t, std::uint32_t>, Firsts> groups;
		for (const auto& row : a_rows) {
			if (row.probe != a_a && row.probe != a_b) {
				continue;
			}
			auto& g = groups[{ row.frame, a_sameTag ? row.tag : 0u }];
			auto& first = row.probe == a_a ? g.a : g.b;
			if (!first || row.seq < *first) {
				first = row.seq;
			}
		}
		Ordering out;
		for (const auto& [key, g] : groups) {
			if (g.a && g.b) {
				++out.groups;
				if (*g.a < *g.b) {
					++out.held;
				} else {
					++out.broke;
					if (!out.firstBroke) {
						out.firstBroke = key.first;
					}
				}
			} else if (g.a) {
				++out.onlyA;
			} else {
				++out.onlyB;
			}
		}
		return out;
	}

	inline std::string Describe(const Ordering& a_order, std::string_view a_a, std::string_view a_b, bool a_sameTag)
	{
		return std::format("order {}<{}{} groups={} held={} broke={} onlyA={} onlyB={} firstBroke={}", a_a, a_b, a_sameTag ? " same" : "", a_order.groups, a_order.held, a_order.broke,
			a_order.onlyA, a_order.onlyB, a_order.firstBroke ? std::to_string(*a_order.firstBroke) : std::string{ "none" });
	}

	// --- "none of C between A and B" ---

	// Over the ring's rows: in each frame where a ran and b ran after it, the rows of the a_inside probes that came after
	// a's first row and before b's last one (the span the engine's step takes: +4C18D0 to the last +16884A0 wait).
	struct Between
	{
		std::uint32_t                frames = 0;  // frames with the span
		std::uint32_t                inside = 0;  // rows inside a span
		std::optional<std::uint32_t> firstInside;  // the first frame with one
		std::optional<std::uint16_t> firstProbe;   // ... and its probe
	};

	inline Between Inside(std::span<const Row> a_rows, std::uint16_t a_a, std::uint16_t a_b, std::span<const std::size_t> a_inside)
	{
		struct Span
		{
			std::optional<std::uint64_t> begin, end;
		};
		std::map<std::uint32_t, Span> spans;
		for (const auto& row : a_rows) {
			auto& s = spans[row.frame];
			if (row.probe == a_a && !s.begin) {
				s.begin = row.seq;
			} else if (row.probe == a_b && s.begin && row.seq > *s.begin) {
				s.end = row.seq;
			}
		}
		Between out;
		for (const auto& [frame, s] : spans) {
			out.frames += s.begin && s.end ? 1 : 0;
		}
		for (const auto& row : a_rows) {
			if (std::ranges::find(a_inside, static_cast<std::size_t>(row.probe)) == a_inside.end()) {
				continue;
			}
			const auto it = spans.find(row.frame);
			if (it == spans.end() || !it->second.begin || !it->second.end || row.seq <= *it->second.begin || row.seq >= *it->second.end) {
				continue;
			}
			++out.inside;
			if (!out.firstInside) {
				out.firstInside = row.frame;
				out.firstProbe = row.probe;
			}
		}
		return out;
	}

	inline std::string Describe(const Between& a_between, std::string_view a_a, std::string_view a_b)
	{
		const auto probe = a_between.firstProbe && *a_between.firstProbe < Probes::COUNT ? Probes::PROBES[*a_between.firstProbe].name : std::string_view{ "none" };
		return std::format("between {}..{} frames={} inside={} firstInside={} firstProbe={}", a_a, a_b, a_between.frames, a_between.inside,
			a_between.firstInside ? std::to_string(*a_between.firstInside) : std::string{ "none" }, probe);
	}

	// --- the command's words ---

	// "all", or names split by commas (a name the table lacks: nothing, and a_bad names it).
	inline std::optional<std::vector<std::size_t>> ParseProbes(std::string_view a_text, std::string* a_bad = nullptr)
	{
		std::vector<std::size_t> out;
		if (a_text == "all") {
			for (std::size_t i = 0; i < Probes::COUNT; ++i) {
				out.push_back(i);
			}
			return out;
		}
		while (!a_text.empty()) {
			const auto comma = a_text.find(',');
			const auto name = a_text.substr(0, comma);
			a_text.remove_prefix(comma == std::string_view::npos ? a_text.size() : comma + 1);
			if (name.empty()) {
				continue;
			}
			const auto i = Probes::Find(name);
			if (i == Probes::COUNT) {
				if (a_bad) {
					*a_bad = name;
				}
				return std::nullopt;
			}
			if (std::ranges::find(out, i) == out.end()) {
				out.push_back(i);
			}
		}
		if (out.empty()) {
			if (a_bad) {
				a_bad->clear();
			}
			return std::nullopt;
		}
		return out;
	}

	// A form ID as the dev channel writes them: hex, with or without 0x. Nothing for 0 or anything else.
	inline std::optional<std::uint32_t> ParseFormId(std::string_view a_text)
	{
		if (a_text.starts_with("0x") || a_text.starts_with("0X")) {
			a_text.remove_prefix(2);
		}
		if (a_text.empty() || a_text.size() > 8) {
			return std::nullopt;
		}
		std::uint32_t value = 0;
		for (const auto c : a_text) {
			value <<= 4;
			if (c >= '0' && c <= '9') {
				value |= static_cast<std::uint32_t>(c - '0');
			} else if (c >= 'a' && c <= 'f') {
				value |= static_cast<std::uint32_t>(c - 'a' + 10);
			} else if (c >= 'A' && c <= 'F') {
				value |= static_cast<std::uint32_t>(c - 'A' + 10);
			} else {
				return std::nullopt;
			}
		}
		return value == 0 ? std::nullopt : std::optional{ value };
	}
}
