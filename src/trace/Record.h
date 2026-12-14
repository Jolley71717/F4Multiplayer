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
#include <tuple>
#include <utility>
#include <vector>

// What the engine trace keeps of each probe's calls (docs/ENGINE-TRACE.md), free of the game so it can be tested.
//
// Record runs inside the engine's functions, on whichever thread called them (the main thread, the job threads,
// Havok's), many thousands of times a second: it takes no lock and allocates nothing. Its counters are relaxed atomics;
// the ring is a fixed array each call takes the next slot of with one fetch_add and fills seqlock-style: the writer
// claims the slot (its sequence marked as being written, by compare-exchange, only from an older row), writes the
// fields, and sets the sequence. A writer that finds the slot claimed by another, or holding a newer row (it was
// preempted while the ring went round), drops its row and counts it (`lost`), so no row is ever two calls' halves; a
// reader skips (and counts) a slot whose sequence isn't its row's before and after. The ring keeps the newest rows: an
// older one is written over once it has gone round (`dropped` says how many). An order check over a ring that dropped
// or lost rows says `unproven`, never `pass`. Everything else (the filter's player list, the dump, the order check) runs on the main thread.
namespace Trace
{
	inline constexpr std::uint32_t NO_FRAME = 0xFFFFFFFF;
	inline constexpr std::size_t   THREAD_SLOTS = 8;   // distinct threads named per probe; more is said as "+"
	inline constexpr std::size_t   PLAYER_SLOTS = 16;  // the `players` filter's form IDs
	inline constexpr std::size_t   RING_SIZE = std::size_t{ 1 } << 18;  // rows, a power of two (8 MB, made at the first `on`): over a minute of the default ordered probes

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
		[[nodiscard]] std::uint64_t Written() const { return Number(head.load(std::memory_order_relaxed)); }

		void Push(std::uint16_t a_probe, std::uint32_t a_frame, std::uint32_t a_thread, bool a_main, std::uint32_t a_tag, std::uint32_t a_extra)
		{
			// The row's number and the clear's generation come together: a writer that took its number before a `clear`
			// can't write into the cleared ring as if it were new.
			const auto taken = head.fetch_add(1, std::memory_order_relaxed);
			const auto gen = taken & GENERATION;
			const auto n = Number(taken);
			const auto mine = gen | (n + 1);
			auto&      s = slots[n & mask];
			auto       seq = s.seq.load(std::memory_order_relaxed);
			for (;;) {
				const bool busy = (seq & WRITING) != 0;  // another writer is in the slot
				const bool newer = (seq & GENERATION) == gen ? Number(seq) >= n + 1 : (seq & GENERATION) > gen;
				if (busy || newer) {
					if ((head.load(std::memory_order_relaxed) & GENERATION) == gen) {  // a row from before a clear is no loss
						lost.fetch_add(1, std::memory_order_relaxed);
					}
					return;
				}
				if (s.seq.compare_exchange_weak(seq, mine | WRITING, std::memory_order_acq_rel, std::memory_order_relaxed)) {
					break;
				}
			}
			std::atomic_thread_fence(std::memory_order_release);  // the claim is seen before any field
			s.frame.store(a_frame, std::memory_order_relaxed);
			s.thread.store(a_thread, std::memory_order_relaxed);
			s.tag.store(a_tag, std::memory_order_relaxed);
			s.extra.store(a_extra, std::memory_order_relaxed);
			s.probe.store(static_cast<std::uint32_t>(a_probe) | (a_main ? 0x10000u : 0u), std::memory_order_relaxed);
			s.seq.store(mine, std::memory_order_release);
		}

		// The rows still held, oldest first. A slot being written, written over since, or whose writer gave it up is left
		// out and counted in a_skipped.
		[[nodiscard]] std::vector<Row> Read(std::uint64_t* a_skipped = nullptr) const
		{
			const auto       top = head.load(std::memory_order_acquire);
			const auto       gen = top & GENERATION;
			const auto       end = Number(top);
			const auto       begin = end > Capacity() ? end - Capacity() : 0;
			std::vector<Row> out;
			std::uint64_t    skipped = 0;
			out.reserve(static_cast<std::size_t>(end - begin));
			for (auto n = begin; n < end; ++n) {
				const auto& s = slots[n & mask];
				const auto  want = gen | (n + 1);
				if (s.seq.load(std::memory_order_acquire) != want) {
					++skipped;
					continue;
				}
				Row row{ .seq = n, .frame = s.frame.load(std::memory_order_relaxed), .thread = s.thread.load(std::memory_order_relaxed),
					.tag = s.tag.load(std::memory_order_relaxed), .extra = s.extra.load(std::memory_order_relaxed) };
				const auto probe = s.probe.load(std::memory_order_relaxed);
				std::atomic_thread_fence(std::memory_order_acquire);
				if (s.seq.load(std::memory_order_relaxed) != want) {
					++skipped;
					continue;
				}
				row.probe = static_cast<std::uint16_t>(probe & 0xFFFF);
				row.main = (probe & 0x10000) != 0;
				out.push_back(row);
			}
			if (a_skipped) {
				*a_skipped = skipped;
			}
			return out;
		}

		// Rows a writer gave up (the slot claimed by another writer, or already holding a newer row: it was preempted while
		// the ring went round).
		[[nodiscard]] std::uint64_t Lost() const { return lost.load(std::memory_order_relaxed); }

		// Rows written over before anyone read them.
		[[nodiscard]] std::uint64_t Dropped() const
		{
			const auto n = Written();
			return n > Capacity() ? n - Capacity() : 0;
		}

		// Empty again: a new generation, so rows still being written from before are left out.
		void Clear()
		{
			const auto next = ((head.load(std::memory_order_relaxed) & GENERATION) + (std::uint64_t{ 1 } << NUMBER_BITS)) & GENERATION;
			head.store(next, std::memory_order_release);
			lost.store(0, std::memory_order_relaxed);
		}

	private:
		static constexpr unsigned      NUMBER_BITS = 48;
		static constexpr std::uint64_t NUMBER = (std::uint64_t{ 1 } << NUMBER_BITS) - 1;
		static constexpr std::uint64_t WRITING = std::uint64_t{ 1 } << 63;
		static constexpr std::uint64_t GENERATION = ~NUMBER & ~WRITING;  // bits 48-62: the clears so far

		static constexpr std::uint64_t Number(std::uint64_t a_value) { return a_value & NUMBER; }

		struct Slot
		{
			std::atomic<std::uint64_t> seq{ 0 };  // its generation | its row's number + 1, with WRITING while a writer has it
			std::atomic<std::uint32_t> frame{ 0 };
			std::atomic<std::uint32_t> thread{ 0 };
			std::atomic<std::uint32_t> tag{ 0 };
			std::atomic<std::uint32_t> extra{ 0 };
			std::atomic<std::uint32_t> probe{ 0 };  // the probe, and 0x10000 for the main thread
		};

		std::unique_ptr<Slot[]>    slots;
		std::size_t                mask;
		std::atomic<std::uint64_t> head{ 0 };  // the generation | the next row's number
		std::atomic<std::uint64_t> lost{ 0 };
	};

	// What a ring read is missing: rows written over (dropped), and rows a writer gave up or a reader found mid-write
	// (lost). Either one leaves an order check `unproven`.
	struct Evidence
	{
		std::uint64_t dropped = 0;
		std::uint64_t lost = 0;

		[[nodiscard]] bool Whole() const { return dropped == 0 && lost == 0; }
	};

	struct Snapshot
	{
		std::vector<Row> rows;
		Evidence         evidence;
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

		// The ring, made the first time tracing is turned on (8 MB a plugin that never traces doesn't hold). Main thread,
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
			// The plugin's own marks are never filtered: a copy or a stand-in disabled may be on no players list (any longer).
			if (Probes::PROBES[a_probe].actor && Probes::PROBES[a_probe].kind != Probes::Kind::kMark && !filter.Passes(a_tag)) {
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

		// The ring's rows, and what it is missing: what an order check stands on.
		[[nodiscard]] Snapshot Take() const
		{
			Snapshot out;
			if (const auto r = ring.load(std::memory_order_acquire)) {
				std::uint64_t skipped = 0;
				out.rows = r->Read(&skipped);
				out.evidence = { .dropped = r->Dropped(), .lost = r->Lost() + skipped };
			}
			return out;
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

	// --- the verdict ---

	// What an order check proves: `pass` only with evidence (a group or a span to judge) and a whole ring (nothing
	// dropped, nothing lost); `unproven` when rows are missing (a pass could be rows written over, a break a row lost);
	// `empty` when there was nothing to judge; `fail` when the rows show the order broken. A plan asserts `verdict=pass`.
	inline std::string_view Verdict(const Evidence& a_evidence, bool a_broken, bool a_judged)
	{
		if (!a_evidence.Whole()) {
			return "unproven";
		}
		if (a_broken) {
			return "fail";
		}
		return a_judged ? "pass" : "empty";
	}

	// --- "A ran before B" ---

	// Over the ring's rows: each frame (with a_sameTag, each frame and tag: one actor's) where both probes ran, whether
	// a's first call came before b's first call. With a_sameTag, when both probes' extra names a form (Probes::NamesForm:
	// a give's item and an equip's), the group is that form's too, so a give and an equip of other items in the frame
	// say nothing of this item's.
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
		const bool byForm = a_sameTag && a_a < Probes::COUNT && a_b < Probes::COUNT && Probes::NamesForm(Probes::PROBES[a_a].extra) &&
		                    Probes::NamesForm(Probes::PROBES[a_b].extra);
		std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, Firsts> groups;
		for (const auto& row : a_rows) {
			if (row.probe != a_a && row.probe != a_b) {
				continue;
			}
			auto& g = groups[{ row.frame, a_sameTag ? row.tag : 0u, byForm ? row.extra : 0u }];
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
						out.firstBroke = std::get<0>(key);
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

	inline std::string Describe(const Ordering& a_order, std::string_view a_a, std::string_view a_b, bool a_sameTag, const Evidence& a_evidence)
	{
		return std::format("order {}<{}{} groups={} held={} broke={} onlyA={} onlyB={} firstBroke={} dropped={} lost={} verdict={}", a_a, a_b, a_sameTag ? " same" : "",
			a_order.groups, a_order.held, a_order.broke, a_order.onlyA, a_order.onlyB, a_order.firstBroke ? std::to_string(*a_order.firstBroke) : std::string{ "none" },
			a_evidence.dropped, a_evidence.lost, Verdict(a_evidence, a_order.broke > 0, a_order.groups > 0));
	}

	// --- "none of C inside S" ---

	// Over the ring's rows: the spans of a span probe on the main thread, from each row with extra 0 (entered, begins) to
	// its matching row with extra 1 (returned, ends), nested ones counted once; and the rows of the a_inside probes in
	// them. A wrap probe and f4mp_frame write such pairs (JobList_MainStep too, but on the serving thread: no spans, only
	// offMain; `window` is the check for it). Inside rows on the main thread ran within the span: nested in it (a pump the
	// engine ran, our frame message in it). Rows on other threads in a span's time are `concurrent`, not inside. Frames don't come into it: the span is the anchor, and `split` says how many spans saw
	// BSGraphics::State's frame count tick between their two rows (where the engine's frame turns, as the rig confirms).
	struct Between
	{
		std::uint32_t                spans = 0;       // whole spans (entered and returned) on the main thread
		std::uint32_t                inside = 0;      // a_inside rows on the main thread inside a span
		std::uint32_t                concurrent = 0;  // a_inside rows of other threads in a span's time
		std::uint32_t                split = 0;       // spans whose two rows have different frame numbers
		std::uint32_t                open = 0;        // ends with no begin (cut off by the ring), and the last begin if not ended yet
		std::uint32_t                stale = 0;       // begins never ended and not the last (an exception out of the span): unproven
		std::uint32_t                offMain = 0;     // the span probe's rows on other threads (not spans: the anchor is the main thread's)
		std::optional<std::uint32_t> firstInside;     // the first frame with an inside row
		std::optional<std::uint16_t> firstProbe;      // ... and its probe
	};

	inline Between Inside(std::span<const Row> a_rows, std::uint16_t a_span, std::span<const std::size_t> a_inside)
	{
		Between                    out;
		std::vector<std::uint64_t> begun;          // the open begins' row numbers, innermost last
		std::optional<std::uint64_t> lastBegin;    // the span probe's last begin on the main thread
		std::uint32_t              beganIn = 0;    // the frame the outermost open span began in
		for (const auto& row : a_rows) {
			if (row.probe == a_span) {
				if (!row.main) {
					++out.offMain;
				} else if (row.extra == 0) {
					if (begun.empty()) {
						beganIn = row.frame;
					}
					begun.push_back(row.seq);
					lastBegin = row.seq;
				} else if (begun.empty()) {
					++out.open;  // its begin was before the ring's oldest row
				} else {
					begun.pop_back();
					if (begun.empty()) {
						++out.spans;
						out.split += row.frame != beganIn ? 1 : 0;
					}
				}
				continue;
			}
			if (begun.empty() || std::ranges::find(a_inside, static_cast<std::size_t>(row.probe)) == a_inside.end()) {
				continue;
			}
			if (!row.main) {
				++out.concurrent;
				continue;
			}
			++out.inside;
			if (!out.firstInside) {
				out.firstInside = row.frame;
				out.firstProbe = row.probe;
			}
		}
		// The last begin still open is a span in progress. Any other open begin never returned (an exception unwound out of
		// the function past the stub): every row after it looked inside, so the check proves nothing.
		if (!begun.empty()) {
			const bool inProgress = begun.back() == lastBegin;
			out.open += inProgress ? 1 : 0;
			out.stale = static_cast<std::uint32_t>(begun.size()) - (inProgress ? 1 : 0);
		}
		return out;
	}

	inline std::string Describe(const Between& a_between, std::string_view a_span, const Evidence& a_evidence)
	{
		const auto probe = a_between.firstProbe && *a_between.firstProbe < Probes::COUNT ? Probes::PROBES[*a_between.firstProbe].name : std::string_view{ "none" };
		return std::format("between {} spans={} inside={} concurrent={} split={} open={} stale={} offMain={} firstInside={} firstProbe={} dropped={} lost={} verdict={}",
			a_span, a_between.spans, a_between.inside, a_between.concurrent, a_between.split, a_between.open, a_between.stale, a_between.offMain,
			a_between.firstInside ? std::to_string(*a_between.firstInside) : std::string{ "none" }, probe, a_evidence.dropped, a_evidence.lost,
			a_between.stale > 0 ? std::string_view{ "unproven" } : Verdict(a_evidence, a_between.inside > 0, a_between.spans > 0));
	}

	// --- "none of these ran in that stretch", on every thread ---

	// Over the ring's rows in the order they were written (one sequence for all threads): a window opens at a row of
	// a_open and closes at the next row of a_close, whatever thread wrote them. A wrap's rows and f4mp_frame's have two
	// ends: such a probe opens a window only as it begins (extra 0) and closes one only as it ends (extra 1). More opens
	// before the close keep the one window. A listed row written while a window is open is inside; one written while none
	// is, outside. Rows before the ring's first open are early (their window's open may be written over), and the rows of
	// a window still open at the end are pending: neither is judged. f4mp_frame's begins inside windows are counted too:
	// whether the plugin's frame work falls in the stretch at all.
	struct Window
	{
		std::uint32_t                windows = 0;  // opened and closed
		std::uint32_t                inside = 0;   // listed rows inside a closed window
		std::uint32_t                outside = 0;  // listed rows outside any window, after the first open
		std::uint32_t                early = 0;    // listed rows before the first open
		std::uint32_t                pending = 0;  // listed rows in a window not closed by the ring's end
		std::uint32_t                open = 0;     // 1 when the last window is still open
		std::uint32_t                frames = 0;   // f4mp_frame begins inside a closed window
		std::optional<std::uint32_t> firstInside;  // the first frame with an inside row
		std::optional<std::uint16_t> firstProbe;   // ... and its probe
		std::optional<std::uint32_t> firstOutside;  // the first frame with an outside row
	};

	// Whether a_row of a_probe opens (a_end false) or closes (a_end true) a window.
	inline bool IsEnd(const Row& a_row, std::size_t a_probe, bool a_end)
	{
		if (a_row.probe != a_probe) {
			return false;
		}
		const auto& p = Probes::PROBES[a_probe];
		const bool  twoEnds = p.kind == Probes::Kind::kWrap || (p.kind == Probes::Kind::kMark && p.mark == MarkId::kFrame);
		return !twoEnds || a_row.extra == (a_end ? 1u : 0u);
	}

	inline Window Windows(std::span<const Row> a_rows, std::size_t a_open, std::size_t a_close, std::span<const std::size_t> a_listed)
	{
		Window                       out;
		const auto                   frame = Probes::FindMark(static_cast<std::uint32_t>(MarkId::kFrame));
		bool                         seenOpen = false;
		bool                         in = false;
		std::uint32_t                inside = 0;  // the open window's, judged when it closes
		std::uint32_t                frames = 0;
		std::optional<std::uint32_t> firstFrame;
		std::optional<std::uint16_t> firstProbe;
		for (const auto& row : a_rows) {
			const bool listed = std::ranges::find(a_listed, static_cast<std::size_t>(row.probe)) != a_listed.end();
			// A listed row is judged before it opens or closes anything: a probe both listed and the close is outside.
			if (listed) {
				if (in) {
					++inside;
					if (!firstFrame) {
						firstFrame = row.frame;
						firstProbe = row.probe;
					}
				} else if (!seenOpen) {
					++out.early;
				} else {
					++out.outside;
					if (!out.firstOutside) {
						out.firstOutside = row.frame;
					}
				}
			}
			if (in && row.probe == frame && row.extra == 0) {
				++frames;
			}
			if (!in && IsEnd(row, a_open, false)) {
				in = true;
				seenOpen = true;
				inside = 0;
				frames = 0;
				firstFrame.reset();
				firstProbe.reset();
			} else if (in && IsEnd(row, a_close, true)) {
				in = false;
				++out.windows;
				out.inside += inside;
				out.frames += frames;
				if (firstFrame && !out.firstInside) {
					out.firstInside = firstFrame;
					out.firstProbe = firstProbe;
				}
			}
		}
		if (in) {
			out.open = 1;
			out.pending = inside;
		}
		return out;
	}

	// a_outside: the check is that every listed row is inside a window (the stretch covers them), not that none is.
	inline std::string Describe(const Window& a_window, std::string_view a_open, std::string_view a_close, bool a_outside, const Evidence& a_evidence)
	{
		const auto probe = a_window.firstProbe && *a_window.firstProbe < Probes::COUNT ? Probes::PROBES[*a_window.firstProbe].name : std::string_view{ "none" };
		const auto frame = [](const std::optional<std::uint32_t>& a_frame) { return a_frame ? std::to_string(*a_frame) : std::string{ "none" }; };
		const bool broken = a_outside ? a_window.outside > 0 : a_window.inside > 0;
		const bool judged = a_window.windows > 0 && (!a_outside || a_window.inside > 0);
		return std::format("window {} {}{} windows={} inside={} outside={} early={} pending={} open={} frames={} firstInside={} firstProbe={} firstOutside={} dropped={} lost={} verdict={}",
			a_open, a_close, a_outside ? " outside" : "", a_window.windows, a_window.inside, a_window.outside, a_window.early, a_window.pending, a_window.open,
			a_window.frames, frame(a_window.firstInside), probe, frame(a_window.firstOutside), a_evidence.dropped, a_evidence.lost, Verdict(a_evidence, broken, judged));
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
